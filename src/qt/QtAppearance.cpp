#include "QtAppearance.hpp"
#include "CompactStyle.hpp"
#include "QtAccent.hpp"
#include <QApplication>
#include <QFont>
#include <QPalette>

void ApplyQtAppearance(QApplication& app, bool light) {
  app.setStyle(new CompactStyle);
  InstallWindowScreenFit();
  InstallWheelNeedsFocus();
  InstallPopupPolish();
  app.setFont(QFont("Segoe UI", 9));
  app.setProperty("defaultQtStyle", true);
  app.setProperty("cadLightTheme", light);
  if (light) {
  // Explicit light roles keep Fusion light even when Windows uses dark mode.
  QPalette palette(QColor("#f0f0f0"));
  palette.setColor(QPalette::Window, QColor("#f0f0f0"));
  palette.setColor(QPalette::WindowText, QColor("#202020"));
  palette.setColor(QPalette::Base, Qt::white);
  palette.setColor(QPalette::AlternateBase, QColor("#f7f7f7"));
  palette.setColor(QPalette::Text, QColor("#202020"));
  palette.setColor(QPalette::Button, QColor("#f0f0f0"));
  palette.setColor(QPalette::ButtonText, QColor("#202020"));
  palette.setColor(QPalette::Highlight, QColor(QtAccentFor(false).fill));
  palette.setColor(QPalette::HighlightedText, Qt::white);
  palette.setColor(QPalette::Link, QColor(QtAccentFor(false).link));
  palette.setColor(QPalette::PlaceholderText, QColor("#66696c"));
  palette.setColor(QPalette::ToolTipBase, QColor("#ffffe1"));
  palette.setColor(QPalette::ToolTipText, Qt::black);
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#666666"));
  palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#666666"));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#666666"));
  palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor("#d9d9d9"));
  palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor("#808080"));
  app.setPalette(palette);
  app.setStyleSheet(QtApplyAccent(QString::fromLatin1(R"(
    QDialog, QMessageBox { background:#f3f5f8; color:#1f2730; }
    QMainWindow::separator { background:#c2cbd5; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:#cfd6df; border-left:1px solid #f7f9fb; border-right:1px solid #b5bfca; border-top:1px solid #f7f9fb; border-bottom:1px solid #b5bfca; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:#e7ebf0; }
    QToolBar#ribbonBar { background:#edf0f4; border-top:1px solid #d4dae2; border-bottom:1px solid #c6ced8; }
    #editorTitleBar { background:#e6e9ee; border-bottom:1px solid #cdd4dd; }
    #windowBrandTitle { color:#202b36; font-size:13px; font-weight:600; background:transparent; }
    QToolButton { border:1px solid transparent; border-radius:5px; padding:2px 5px; }
    QToolButton:hover { background:#e9eff5; border-color:#c2ccd7; }
    QToolButton:pressed, QToolButton:checked { background:#f8e5cd; border-color:@strong@; color:#1a2229; }
    QToolButton:focus { border:1px solid @strong@; }
    #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
    #ribbon::pane { border:1px solid #cbd4de; border-radius:6px; top:-1px; background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #ffffff,stop:1 #f5f7fa); }
    #ribbon QToolButton, #ribbonSharedLayers QToolButton { font-size:11px; color:#232f3a; padding:1px 4px; border:1px solid transparent; border-radius:5px; background:transparent; }
    #ribbon QToolButton:hover, #ribbonSharedLayers QToolButton:hover { background:#e9eff5; border-color:#c3ceda; color:#151e26; }
    #ribbon QToolButton:pressed, #ribbon QToolButton:checked, #ribbon QToolButton:open, #ribbonSharedLayers QToolButton:pressed, #ribbonSharedLayers QToolButton:checked, #ribbonSharedLayers QToolButton:open { background:#f8e5cd; border-color:@strong@; color:#1a2229; }
    #ribbon QToolButton:disabled, #ribbonSharedLayers QToolButton:disabled { color:#8e9aa6; background:transparent; border-color:transparent; }
    #ribbon QComboBox, #ribbon QAbstractSpinBox, #ribbonSharedLayers QComboBox { font-size:11px; padding:0 20px 0 6px; min-height:16px; border-radius:4px; background:#ffffff; border:1px solid #c7d0da; }
    #ribbon QComboBox:hover, #ribbon QAbstractSpinBox:hover, #ribbonSharedLayers QComboBox:hover { background:#f8fafc; border-color:#98a7b6; }
    #ribbon QComboBox:on, #ribbon QComboBox:focus, #ribbonSharedLayers QComboBox:on, #ribbonSharedLayers QComboBox:focus { border-color:@strong@; }
    #ribbon QToolButton::menu-indicator, #ribbonSharedLayers QToolButton::menu-indicator { width:8px; height:8px; }
    #statusAnnotationScale { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton[popupMode="1"] { padding-right:16px; }
    #ribbon QToolButton::menu-button { border:0; width:12px; }
    #ribbonMinimize { border:1px solid transparent; border-radius:5px; padding:0; background:transparent; }
    #ribbonMinimize:hover { background:#dfe6ee; border-color:#c2ccd7; }
    #ribbonTabMenu, #ribbonCompactLayers { background:#ffffff; color:#232f3a; border:1px solid #c4cdd7; border-radius:5px; padding:1px 9px; font-size:11px; font-weight:500; }
    #ribbonTabMenu:hover, #ribbonCompactLayers:hover { background:#edf2f7; border-color:#9aa9b8; }
    #ribbon QWidget[ribbonPanel="true"] { background:transparent; border-right:1px solid #dfe5ec; }
    #ribbonSharedLayers { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #ffffff,stop:1 #f5f7fa); border:1px solid #cbd4de; border-radius:6px; }
    #ribbonSharedLayers QWidget[ribbonPanel="true"] { background:transparent; border:0; }
    #ribbonPanelLabel { color:#6a7886; font-size:9.5px; font-weight:500; border:0; background:transparent; padding:1px 4px 0 4px; }
    #ribbon QTabBar { background:transparent; }
    QGroupBox { background:#ffffff; border:1px solid #d2dbe4; border-radius:6px; margin-top:10px; padding:12px 10px 9px 10px; font-weight:600; color:#23303d; }
    QGroupBox::title { subcontrol-origin:margin; subcontrol-position:top left; left:10px; padding:1px 6px; color:#8c4e08; background:#f3f5f8; border-radius:3px; font-size:11px; font-weight:600; }
    QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { background:transparent; }
    QTabWidget::pane { border:1px solid #cfd8e2; border-radius:6px; background:#ffffff; top:-1px; }
    QTabBar::tab { background:#e9eef4; color:#4f5f6e; border:1px solid #d1dae3; border-bottom:2px solid transparent; border-top-left-radius:5px; border-top-right-radius:5px; padding:4px 12px; margin-right:2px; font-weight:500; }
    QTabBar::tab:selected { background:#ffffff; color:#19212a; border-color:#c2ccd7; border-bottom:2px solid @strong@; font-weight:600; }
    QTabBar::tab:hover:!selected { background:#f3f6fa; color:#1f2832; border-color:#bcc7d3; }
    QTabBar::tab:right { border-radius:0 5px 5px 0; border-bottom:1px solid #d1dae3; border-left:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:right:selected { background:#ffffff; color:#19212a; border-color:#c2ccd7; border-left:2px solid @strong@; font-weight:600; }
    QTabBar::tab:left { border-radius:5px 0 0 5px; border-bottom:1px solid #d1dae3; border-right:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:left:selected { background:#ffffff; color:#19212a; border-color:#c2ccd7; border-right:2px solid @strong@; font-weight:600; }
    #drawingTabs::tab { padding:1px 8px; }
    #drawingTabRow { background:#e8ecf1; border-top:1px solid #d6dde4; border-bottom:1px solid #c2cbd6; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:#394752; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:#20262d; background:#b5bec7; }
    QToolButton#drawingTabNew { color:#66727e; font-size:15px; font-weight:500; border:1px solid transparent; border-radius:4px; padding:0; margin-left:2px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:#dfe5eb; border-color:#cbd4de; }
    QToolButton#manageLayoutsButton { color:#66727e; border:1px solid transparent; border-radius:4px; padding:0; background:transparent; }
    QToolButton#manageLayoutsButton:hover { color:#1f2831; background:#dfe5eb; border-color:#cbd4de; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock, QDockWidget#surveyReports, QDockWidget#layerManagerDock, QDockWidget#alignmentLayoutDock { background:#ffffff; border:1px solid #c2cbd6; border-top-color:#ffffff; border-left-color:#f7f8f9; border-radius:5px; }
    QLabel#viewportObjectHoverCard { background:#f8fafc; border:1px solid #c5cdd7; border-radius:6px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #f5f7f9,stop:1 #e7ebf0); border:1px solid #cdd4dc; padding:5px 10px; color:#212a33; font-weight:600; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title, QDockWidget#surveyReports::title, QDockWidget#layerManagerDock::title, QDockWidget#alignmentLayoutDock::title { border-radius:5px 5px 0 0; }
    QTreeView, QTableView, QTableWidget, QListView, QListWidget { background:#ffffff; alternate-background-color:#f7f9fc; color:#1f2831; border:1px solid #cbd4de; border-radius:6px; outline:0; gridline-color:#e5ebf1; selection-background-color:#f8e5cd; selection-color:#1a2229; }
    QTreeView::item, QListView::item, QListWidget::item { min-height:20px; padding:2px 6px; border-radius:4px; }
    QTreeView::item:hover:!selected, QListView::item:hover:!selected, QListWidget::item:hover:!selected { background:rgba(24,38,56,8); }
    QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected { background:#f8e5cd; color:#1a2229; }
    QTableView::item, QTableWidget::item { padding:2px 6px; }
    QTableView::item:selected, QTableWidget::item:selected { background:#f8e5cd; color:#1a2229; }
    QHeaderView::section { background:#eef2f6; border:0; border-right:1px solid #d4dde6; border-bottom:1px solid #c8d2dc; padding:4px 7px; color:#3d4c5b; font-size:11px; font-weight:600; }
    QLineEdit, QAbstractSpinBox, QPlainTextEdit, QTextEdit { background:#ffffff; color:#1f2730; border:1px solid #c4cdd7; border-radius:5px; padding:2px 7px; min-height:20px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:hover, QAbstractSpinBox:hover, QPlainTextEdit:hover, QTextEdit:hover { border-color:#98a7b6; }
    QComboBox { background:#ffffff; color:#1f2730; border:1px solid #c4cdd7; border-radius:5px; padding:2px 22px 2px 8px; min-height:20px; selection-background-color:@fill@; selection-color:white; }
    QComboBox:hover { background:#f8fafc; border-color:#94a2b0; }
    QComboBox:on, QComboBox:focus { background:#ffffff; border:1px solid @strong@; }
    QFrame#comboPopupFrame { background:transparent; border:0; }
    QComboBox QAbstractItemView { background:#ffffff; color:#1f2831; border:1px solid #c2cbd6; border-radius:7px; padding:4px; outline:0; selection-background-color:transparent; selection-color:#1a2229; }
    QComboBox QAbstractItemView::item { min-height:24px; padding:3px 10px; border:1px solid transparent; border-radius:4px; margin:1px 0; }
    QComboBox QAbstractItemView::item:hover { background:rgba(24,38,56,10); color:#182028; }
    QComboBox QAbstractItemView::item:selected { background:#f8e5cd; color:#1a2229; border:1px solid #d9a468; }
    QComboBox QAbstractItemView QScrollBar:vertical { background:transparent; width:7px; margin:4px 1px 4px 0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical { background:rgba(100,114,128,85); min-height:24px; border-radius:3px; margin:0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical:hover { background:rgba(80,94,108,145); }
    QComboBox QAbstractItemView QScrollBar::add-line:vertical, QComboBox QAbstractItemView QScrollBar::sub-line:vertical, QComboBox QAbstractItemView QScrollBar::add-page:vertical, QComboBox QAbstractItemView QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QLineEdit:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus, QTableWidget:focus, QTableView:focus, QTreeView:focus, QListWidget:focus { border:1px solid @strong@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled, QPlainTextEdit:disabled, QTextEdit:disabled { background:#eef1f5; color:#7c8793; border-color:#d4dbe3; }
    QPushButton { background:#ffffff; color:#202b36; border:1px solid #c2cbd6; border-radius:5px; padding:4px 12px; min-height:19px; font-weight:500; }
    QPushButton:hover { background:#edf2f7; border-color:#98a7b6; color:#141c24; }
    QPushButton:pressed, QPushButton:checked { background:#f8e5cd; border-color:@strong@; color:#1a2229; }
    QPushButton:flat { background:transparent; border-color:transparent; }
    QPushButton:flat:hover { background:#e7edf4; border-color:#cbd4de; }
    QDialogButtonBox QPushButton:default, QPushButton#settingsOk, QPushButton#pdfAttachConfirm, QPushButton[primaryAction="true"], QPushButton[primary="true"] { background:@fill@; color:#ffffff; border:1px solid @strong@; font-weight:600; }
    QDialogButtonBox QPushButton:default:hover, QPushButton#settingsOk:hover, QPushButton#pdfAttachConfirm:hover, QPushButton[primaryAction="true"]:hover, QPushButton[primary="true"]:hover { background:@fillHover@; border-color:@strong@; color:#ffffff; }
    QDialogButtonBox QPushButton:default:pressed, QPushButton#settingsOk:pressed, QPushButton#pdfAttachConfirm:pressed, QPushButton[primaryAction="true"]:pressed, QPushButton[primary="true"]:pressed { background:#7d4205; color:#ffffff; }
    QPushButton:disabled, QDialogButtonBox QPushButton:default:disabled, QPushButton[primaryAction="true"]:disabled, QPushButton[primary="true"]:disabled { background:#eef1f5; color:#8894a0; border-color:#d4dbe3; font-weight:500; }
    QAbstractItemView::indicator { width:14px; height:14px; border-radius:3px; border:1px solid #96a4b2; background:#ffffff; }
    QAbstractItemView::indicator:hover { border-color:@strong@; }
    QAbstractItemView::indicator:checked { background:@fill@; border-color:@strong@; }
    QCheckBox, QRadioButton { color:#26323d; spacing:6px; }
    QRadioButton::indicator { width:14px; height:14px; border:1px solid #9eabb8; border-radius:7px; background:#ffffff; }
    QRadioButton::indicator:hover { border-color:@strong@; }
    QRadioButton::indicator:checked { width:8px; height:8px; border:4px solid @strong@; background:#ffffff; }
    QProgressBar { background:#e5ebf1; color:#1f2831; border:1px solid #cbd4de; border-radius:6px; text-align:center; min-height:14px; font-size:11px; }
    QProgressBar::chunk { background:@fill@; border-radius:5px; }
    QSlider::groove:horizontal { height:4px; background:#d0d8e2; border-radius:2px; }
    QSlider::sub-page:horizontal { background:@strong@; border-radius:2px; }
    QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:#ffffff; border:2px solid @strong@; }
    QScrollBar:vertical { background:transparent; width:8px; margin:2px 1px; }
    QScrollBar::handle:vertical { background:rgba(104,118,132,90); min-height:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:vertical:hover { background:rgba(82,96,110,155); }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QScrollBar:horizontal { background:transparent; height:8px; margin:1px 2px; }
    QScrollBar::handle:horizontal { background:rgba(104,118,132,90); min-width:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:horizontal:hover { background:rgba(82,96,110,155); }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background:transparent; width:0; }
    QSplitter::handle { background:#d4dce5; }
    QStatusBar { background:#e8ecf1; border-top:1px solid #c6cfd9; padding:0 10px 0 4px; min-height:28px; }
    QStatusBar QLabel#statusCoordinates { padding:0 8px 0 12px; }
    QStatusBar::item { border:0; }
    QStatusBar QLabel { color:#2f3c49; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"] { background:#ffffff; color:#2b3844; border:1px solid #c4cdd7; border-radius:4px; padding:0 8px; min-height:19px; margin:0 1px; font-size:11px; font-weight:500; }
    QStatusBar QToolButton[draftingMode="true"]:hover { background:#edf2f7; border-color:#98a7b6; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:#f8e5cd; border-color:@strong@; color:#1a2229; font-weight:600; }
    #commandRow { background:#fbfcfd; border:1px solid #b9c3ce; border-radius:6px; }
    #commandConsole { background:#fbfcfd; color:#26313b; border:1px solid #b9c3ce; border-radius:6px; padding:6px 8px; selection-background-color:@fill@; }
    #commandRecent { background:#fbfcfd; color:#4a5662; border:1px solid #d0d8e0; border-radius:6px; padding:6px 11px; }
    #commandHint { background:transparent; color:#1f2831; border:0; border-bottom:1px solid #e1e6eb; padding:7px 11px; }
    #commandRow QToolButton { background:transparent; border:1px solid transparent; border-radius:4px; padding:0; }
    #commandRow QToolButton:hover { background:#edf2f7; border-color:#cbd4de; }
    #commandRow QToolButton:pressed, #commandRow QToolButton:checked { background:@hoverTint@; border-color:@edge@; }
    #commandRow QToolButton::menu-indicator { image:none; width:0; }
    #commandBadge { background:transparent; color:#66727e; border:1px solid transparent; border-radius:3px; padding:0 6px; font-size:10px; font-weight:700; }
    #commandBadge[active="true"] { background:@hoverTint@; color:@link@; border-color:@edge@; }
    #commandInput { background:#ffffff; color:#1f2730; border:1px solid #c4cdd7; border-radius:4px; padding:3px 7px; }
    #commandInput:focus { border:1px solid @strong@; }
    #dynamicInput { background:#fbfcfd; border:1px solid #b9c3ce; border-radius:6px; }
    #dynamicInput QLabel { color:#1f2831; background:transparent; }
    #dynamicInput #dynamicCommand { background:@hoverTint@; color:@link@; border:1px solid @edge@; border-radius:3px; padding:0 5px; font-size:10px; font-weight:700; }
    #dynamicInput #dynamicPrompt { font-weight:600; }
    #dynamicInput #dynamicNotes, #dynamicInput #dynamicFieldLabel { color:#66727e; font-size:11px; }
    #dynamicInput #dynamicAlignmentReadout { color:#2f3c49; border-top:1px solid #dde3e9; padding-top:4px; }
    #dynamicInput[readoutOnly="true"] { background:#f3f5f6; border:1px solid #b8c0c6; border-radius:3px; }
    #dynamicInput[readoutOnly="true"] #dynamicAlignmentReadout { color:#1f2428; border:none; padding:1px 4px; }
    #dynamicInput QLineEdit { color:#1f2730; background:#ffffff; border:1px solid #c4cdd7; border-radius:3px; min-height:18px; padding:0 5px; selection-background-color:@fill@; }
    #dynamicInput QLineEdit[live="true"] { color:#6b7783; }
    #dynamicInput QLineEdit[locked="true"] { color:#1a2229; background:@hoverTint@; border-color:@edge@; font-weight:600; }
    #dynamicInput QLineEdit:focus { border:1px solid @strong@; }
    QToolTip { background:#ffffff; color:#1f2831; border:1px solid #c4cdd7; border-radius:5px; padding:4px 8px; }
    QMenu { background:#ffffff; color:#1f2831; border:1px solid #c2cbd6; border-radius:7px; padding:5px; }
    QMenu::item { padding:5px 24px 5px 24px; border:1px solid transparent; border-radius:4px; margin:1px 0; background:transparent; }
    QMenu::item:disabled { color:#8894a0; background:transparent; border-color:transparent; }
    QMenu::item:selected { background:#f8e5cd; color:#1a2229; border:1px solid #d9a468; }
    QMenu::separator { height:1px; background:#e3e8ee; margin:5px 8px; }
    QMenu::icon { padding-left:6px; }
    QMenu::indicator { width:13px; height:13px; left:6px; border-radius:3px; border:1px solid #b8c2cd; background:#ffffff; }
    QMenu::indicator:checked { background:@fill@; border-color:@strong@; }
    QMenu::indicator:exclusive:checked { border-radius:6px; background:@strong@; border:3px solid #f8e5cd; }
  )") + QtInputSubcontrolStyle(false) + QtTabCloseButtonStyle(false) + QtCheckBoxIndicatorStyle(false), false));
  } else {
  // Graphite surfaces with topo-line amber interaction states (REQ-436); see QtAccent.hpp.
  QPalette palette(QColor("#323941"));
  palette.setColor(QPalette::Window, QColor("#323941"));
  palette.setColor(QPalette::WindowText, QColor("#f0f5fa"));
  palette.setColor(QPalette::Base, QColor("#2a3238"));
  palette.setColor(QPalette::AlternateBase, QColor("#3a444c"));
  palette.setColor(QPalette::Text, QColor("#f0f5fa"));
  palette.setColor(QPalette::Light, QColor("#5d676f"));
  palette.setColor(QPalette::Midlight, QColor("#4d575f"));
  palette.setColor(QPalette::Mid, QColor("#455058"));
  palette.setColor(QPalette::Dark, QColor("#272e33"));
  palette.setColor(QPalette::Shadow, QColor("#22272d"));
  palette.setColor(QPalette::PlaceholderText, QColor("#a5afb6"));
  palette.setColor(QPalette::Button, QColor("#414a51"));
  palette.setColor(QPalette::ButtonText, QColor("#f0f5fa"));
  palette.setColor(QPalette::Highlight, QColor(QtAccentFor(true).fill));
  palette.setColor(QPalette::HighlightedText, Qt::white);
  palette.setColor(QPalette::Link, QColor(QtAccentFor(true).link));
  palette.setColor(QPalette::ToolTipBase, QColor("#3f4951"));
  palette.setColor(QPalette::ToolTipText, QColor("#f2f6fa"));
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor("#49535a"));
  palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor("#92a6b5"));
  app.setPalette(palette);
  app.setStyleSheet(QtApplyAccent(QString::fromLatin1(R"(
    QDialog, QMessageBox { background:#2e353d; color:#edf3f7; }
    QMainWindow::separator { background:#49535a; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:#455058; border-left:1px solid #697279; border-right:1px solid #272e33; border-top:1px solid #697279; border-bottom:1px solid #272e33; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:#2b3339; }
    #editorTitleBar { background:#2d353b; border-bottom:1px solid #465057; }
    #windowBrandTitle { color:#f4f8fc; font-size:13px; font-weight:600; background:transparent; }
    #applicationMenu { background:@fill@; border:1px solid @strong@; border-radius:5px; padding:1px; }
    #applicationMenu:hover { background:@fillHover@; }
    #editorTitleBar QToolButton { color:#eaf4fb; border:1px solid transparent; border-radius:5px; padding:2px 4px; }
    #editorTitleBar QToolButton:hover { background:#455158; border-color:@edge@; }
    #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
    QToolButton { border:1px solid transparent; border-radius:5px; padding:2px 5px; }
    QToolButton:hover { background:#3f4c5a; border-color:#516171; }
    QToolButton:pressed, QToolButton:checked { background:#624422; border-color:@strong@; color:#fff8f0; }
    #ribbonBar { background:#2c343a; border-top:1px solid #3e4853; border-bottom:1px solid #424e5a; }
    #ribbon::pane { border:1px solid #45535f; border-radius:6px; top:-1px; background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #37414d,stop:1 #303944); }
    #ribbon QToolButton, #ribbonSharedLayers QToolButton { font-size:11px; color:#dde6ee; padding:1px 4px; border:1px solid transparent; border-radius:5px; background:transparent; }
    #ribbon QComboBox, #ribbon QAbstractSpinBox, #ribbonSharedLayers QComboBox { font-size:11px; padding:0 20px 0 6px; min-height:16px; border-radius:4px; background:#2a333d; border:1px solid #44525f; }
    #ribbon QComboBox:hover, #ribbon QAbstractSpinBox:hover, #ribbonSharedLayers QComboBox:hover { background:#313b46; border-color:#566675; }
    #ribbon QComboBox:on, #ribbon QComboBox:focus, #ribbonSharedLayers QComboBox:on, #ribbonSharedLayers QComboBox:focus { border-color:@strong@; }
    #ribbon QToolButton::menu-indicator, #ribbonSharedLayers QToolButton::menu-indicator { width:8px; height:8px; }
    #statusAnnotationScale { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton[popupMode="1"] { padding-right:16px; }
    #ribbon QToolButton::menu-button { border:0; width:12px; }
    #ribbonMinimize { border:1px solid transparent; border-radius:5px; padding:0; background:transparent; }
    #ribbonMinimize:hover { background:#3f4c5a; border-color:#4d5e6d; }
    #ribbonTabMenu, #ribbonCompactLayers { background:#37424e; color:#dde6ee; border:1px solid #475662; border-radius:5px; padding:1px 9px; font-size:11px; font-weight:500; }
    #ribbonTabMenu:hover, #ribbonCompactLayers:hover { background:#404d5b; border-color:#566776; }
    #ribbon QToolButton:hover, #ribbonSharedLayers QToolButton:hover { background:#3f4c5a; border-color:#4d5d6c; color:#f6fafd; }
    #ribbon QToolButton:pressed, #ribbon QToolButton:checked, #ribbon QToolButton:open, #ribbonSharedLayers QToolButton:pressed, #ribbonSharedLayers QToolButton:checked, #ribbonSharedLayers QToolButton:open { background:#624422; border-color:@strong@; color:#fff7ec; }
    #ribbon QToolButton:disabled, #ribbonSharedLayers QToolButton:disabled { color:#677682; background:transparent; border-color:transparent; }
    #ribbon QWidget[ribbonPanel="true"] { background:transparent; border-right:1px solid #404c5a; }
    #ribbonSharedLayers { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #37414d,stop:1 #303944); border:1px solid #45535f; border-radius:6px; }
    #ribbonSharedLayers QWidget[ribbonPanel="true"] { background:transparent; border:0; }
    #ribbonPanelLabel { color:#7f8f9d; font-size:9.5px; font-weight:500; border:0; background:transparent; padding:1px 4px 0 4px; }
    #ribbon QTabBar { background:transparent; }
    QGroupBox { background:#333b44; border:1px solid #424f5c; border-radius:6px; margin-top:10px; padding:12px 10px 9px 10px; font-weight:600; color:#e6eef4; }
    QGroupBox::title { subcontrol-origin:margin; subcontrol-position:top left; left:10px; padding:1px 6px; color:#e6b272; background:#2e353d; border-radius:3px; font-size:11px; font-weight:600; }
    QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { background:transparent; }
    QTabWidget::pane { border:1px solid #424f5c; border-radius:6px; background:#313942; top:-1px; }
    QTabBar::tab { background:#2d3640; color:#96a5b2; border:1px solid #404e5a; border-bottom:2px solid transparent; border-top-left-radius:5px; border-top-right-radius:5px; padding:4px 12px; margin-right:2px; font-weight:500; }
    QTabBar::tab:selected { background:#394450; color:#f4f8fc; border-color:#4d5d6c; border-bottom:2px solid @strong@; font-weight:600; }
    QTabBar::tab:hover:!selected { background:#35404c; color:#dfe8ef; border-color:#495866; }
    QTabBar::tab:right { border-radius:0 5px 5px 0; border-bottom:1px solid #404e5a; border-left:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:right:selected { background:#394450; color:#f4f8fc; border-color:#4d5d6c; border-left:2px solid @strong@; font-weight:600; }
    QTabBar::tab:left { border-radius:5px 0 0 5px; border-bottom:1px solid #404e5a; border-right:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:left:selected { background:#394450; color:#f4f8fc; border-color:#4d5d6c; border-right:2px solid @strong@; font-weight:600; }
    #drawingTabRow { background:#2d343c; border-top:1px solid #3b4853; border-bottom:1px solid #4b5966; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:#e0e7ec; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:white; background:#6a7a85; }
    QToolButton#drawingTabNew { color:#93a1ad; font-size:15px; font-weight:500; border:1px solid transparent; border-radius:4px; padding:0; margin-left:2px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:#38444f; border-color:#4b5966; }
    QToolButton#manageLayoutsButton { color:#93a1ad; border:1px solid transparent; border-radius:4px; padding:0; background:transparent; }
    QToolButton#manageLayoutsButton:hover { color:#edf3f7; background:#38444f; border-color:#4b5966; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget { background:#2e353d; border:1px solid #49545b; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock, QDockWidget#surveyReports, QDockWidget#layerManagerDock, QDockWidget#alignmentLayoutDock { background:#2d353b; border:1px solid #4c5863; border-top-color:#5d6b75; border-left-color:#55626c; border-radius:5px; }
    QLabel#viewportObjectHoverCard { background:#333b44; border:1px solid #495864; border-radius:6px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #3c464f,stop:1 #333b44); border:0; border-bottom:1px solid #424e59; padding:5px 10px; color:#edf3f8; font-weight:600; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title, QDockWidget#surveyReports::title, QDockWidget#layerManagerDock::title, QDockWidget#alignmentLayoutDock::title { border-radius:5px 5px 0 0; }
    QTreeView, QTableView, QTableWidget, QListView, QListWidget { background:#2a323b; alternate-background-color:#303944; color:#e6eef4; border:1px solid #43505d; border-radius:6px; outline:0; gridline-color:#3b4955; selection-background-color:#624422; selection-color:#fff8f0; }
    QTreeView::item, QListView::item, QListWidget::item { min-height:20px; padding:2px 6px; border-radius:4px; }
    QTreeView::item:hover:!selected, QListView::item:hover:!selected, QListWidget::item:hover:!selected { background:rgba(255,255,255,10); }
    QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected { background:#624422; color:#fff8f0; }
    QTableView::item, QTableWidget::item { padding:2px 6px; }
    QTableView::item:selected, QTableWidget::item:selected { background:#624422; color:#fff8f0; }
    QHeaderView::section { background:#36404c; border:0; border-right:1px solid #43505d; border-bottom:1px solid #475663; padding:4px 7px; color:#c8d4de; font-size:11px; font-weight:600; }
    QLineEdit, QAbstractSpinBox, QPlainTextEdit, QTextEdit { background:#29313a; color:#edf3f7; border:1px solid #475460; border-radius:5px; padding:2px 7px; min-height:20px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:hover, QAbstractSpinBox:hover, QPlainTextEdit:hover, QTextEdit:hover { border-color:#576877; }
    QComboBox { background:#313942; color:#edf3f7; border:1px solid #475561; border-radius:5px; padding:2px 22px 2px 8px; min-height:20px; selection-background-color:@fill@; selection-color:white; }
    QComboBox:hover { background:#37414d; border-color:#5a6a77; }
    QComboBox:on, QComboBox:focus { background:#323c47; border:1px solid @strong@; }
    QFrame#comboPopupFrame { background:transparent; border:0; }
    QComboBox QAbstractItemView { background:#333b44; color:#e3ecf3; border:1px solid #495864; border-radius:7px; padding:4px; outline:0; selection-background-color:transparent; selection-color:#fff8f0; }
    QComboBox QAbstractItemView::item { min-height:24px; padding:3px 10px; border:1px solid transparent; border-radius:4px; margin:1px 0; }
    QComboBox QAbstractItemView::item:hover { background:rgba(255,255,255,14); color:#f4f8fc; }
    QComboBox QAbstractItemView::item:selected { background:#624422; color:#fff8f0; border:1px solid #895c28; }
    QComboBox QAbstractItemView QScrollBar:vertical { background:transparent; width:7px; margin:4px 1px 4px 0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical { background:rgba(130,148,162,90); min-height:24px; border-radius:3px; margin:0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical:hover { background:rgba(164,182,196,155); }
    QComboBox QAbstractItemView QScrollBar::add-line:vertical, QComboBox QAbstractItemView QScrollBar::sub-line:vertical, QComboBox QAbstractItemView QScrollBar::add-page:vertical, QComboBox QAbstractItemView QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QLineEdit:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus, QTableWidget:focus, QTableView:focus, QTreeView:focus, QListWidget:focus { border:1px solid @strong@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled, QPlainTextEdit:disabled, QTextEdit:disabled { background:#2f3842; color:#6f7d89; border-color:#404c56; }
    QPushButton { background:#38444f; color:#e4edf3; border:1px solid #485764; border-radius:5px; padding:4px 12px; min-height:19px; font-weight:500; }
    QPushButton:hover { background:#414e5b; border-color:#596979; color:#f6fafd; }
    QPushButton:pressed, QPushButton:checked { background:#624422; border-color:@strong@; color:#ffe5c4; }
    QPushButton:flat { background:transparent; border-color:transparent; }
    QPushButton:flat:hover { background:#3c4a56; border-color:#4a5a69; }
    QDialogButtonBox QPushButton:default, QPushButton#settingsOk, QPushButton#pdfAttachConfirm, QPushButton[primaryAction="true"], QPushButton[primary="true"] { background:@fill@; color:#ffffff; border:1px solid @strong@; font-weight:600; }
    QDialogButtonBox QPushButton:default:hover, QPushButton#settingsOk:hover, QPushButton#pdfAttachConfirm:hover, QPushButton[primaryAction="true"]:hover, QPushButton[primary="true"]:hover { background:@fillHover@; border-color:#f7b267; color:#ffffff; }
    QDialogButtonBox QPushButton:default:pressed, QPushButton#settingsOk:pressed, QPushButton#pdfAttachConfirm:pressed, QPushButton[primaryAction="true"]:pressed, QPushButton[primary="true"]:pressed { background:#b05d07; color:#ffffff; }
    QPushButton:disabled, QDialogButtonBox QPushButton:default:disabled, QPushButton[primaryAction="true"]:disabled, QPushButton[primary="true"]:disabled { background:#343e46; color:#6b7a87; border-color:#414e5a; font-weight:500; }
    QAbstractItemView::indicator { width:14px; height:14px; border-radius:3px; border:1px solid #627280; background:#313b46; }
    QAbstractItemView::indicator:hover { border-color:@strong@; }
    QAbstractItemView::indicator:checked { background:@fill@; border-color:@strong@; }
    QCheckBox, QRadioButton { color:#dce6ee; spacing:6px; }
    QRadioButton::indicator { width:14px; height:14px; border:1px solid #5e6c78; border-radius:7px; background:#29313a; }
    QRadioButton::indicator:hover { border-color:@strong@; }
    QRadioButton::indicator:checked { width:8px; height:8px; border:4px solid @strong@; background:#fff4e5; }
    QProgressBar { background:#29313a; color:#edf3f7; border:1px solid #45535f; border-radius:6px; text-align:center; min-height:14px; font-size:11px; }
    QProgressBar::chunk { background:@strong@; border-radius:5px; }
    QSlider::groove:horizontal { height:4px; background:#414e5a; border-radius:2px; }
    QSlider::sub-page:horizontal { background:@strong@; border-radius:2px; }
    QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:#f2f6fa; border:2px solid @strong@; }
    QScrollBar:vertical { background:transparent; width:8px; margin:2px 1px; }
    QScrollBar::handle:vertical { background:rgba(130,148,162,88); min-height:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:vertical:hover { background:rgba(164,182,196,155); }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QScrollBar:horizontal { background:transparent; height:8px; margin:1px 2px; }
    QScrollBar::handle:horizontal { background:rgba(130,148,162,88); min-width:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:horizontal:hover { background:rgba(164,182,196,155); }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background:transparent; width:0; }
    QSplitter::handle { background:#404e5a; }
    QStatusBar { background:#2d343c; border-top:1px solid #414e5a; padding:0 10px 0 4px; min-height:28px; }
    QStatusBar QLabel#statusCoordinates { padding:0 8px 0 12px; }
    QStatusBar::item { border:0; }
    QStatusBar QLabel { color:#c8d4de; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"] { background:#37424e; color:#d5e0e8; border:1px solid #475663; border-radius:4px; padding:0 8px; min-height:19px; margin:0 1px; font-size:11px; font-weight:500; }
    QStatusBar QToolButton[draftingMode="true"]:hover { background:#404d5b; border-color:#566776; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:#624422; border-color:@strong@; color:#ffe5c4; font-weight:600; }
    #commandRow { background:#333b44; border:1px solid #4b5966; border-radius:6px; }
    #commandConsole { background:#2f3842; color:#d5e0e8; border:1px solid #4b5966; border-radius:6px; padding:6px 8px; selection-background-color:@fill@; }
    #commandRecent { background:#333b44; color:#aab7c2; border:1px solid #43525e; border-radius:6px; padding:6px 11px; }
    #commandHint { background:transparent; color:#e6eef4; border:0; border-bottom:1px solid #414e5a; padding:7px 11px; }
    #commandRow QToolButton { background:transparent; border:1px solid transparent; border-radius:4px; padding:0; }
    #commandRow QToolButton:hover { background:#404d5b; border-color:#566776; }
    #commandRow QToolButton:pressed, #commandRow QToolButton:checked { background:@tint@; border-color:#895c28; }
    #commandRow QToolButton::menu-indicator { image:none; width:0; }
    #commandBadge { background:transparent; color:#93a1ad; border:1px solid transparent; border-radius:3px; padding:0 6px; font-size:10px; font-weight:700; }
    #commandBadge[active="true"] { background:@tint@; color:@link@; border-color:#895c28; }
    #commandInput { background:#283039; color:#edf3f7; border:1px solid #465562; border-radius:4px; padding:3px 7px; }
    #commandInput:focus { border:1px solid @strong@; }
    #dynamicInput { background:#333b44; border:1px solid #4b5966; border-radius:6px; }
    #dynamicInput QLabel { color:#e6eef4; background:transparent; }
    #dynamicInput #dynamicCommand { background:@tint@; color:@link@; border:1px solid #895c28; border-radius:3px; padding:0 5px; font-size:10px; font-weight:700; }
    #dynamicInput #dynamicPrompt { font-weight:600; }
    #dynamicInput #dynamicNotes, #dynamicInput #dynamicFieldLabel { color:#93a1ad; font-size:11px; }
    #dynamicInput #dynamicAlignmentReadout { color:#cfdbe4; border-top:1px solid #414e5a; padding-top:4px; }
    #dynamicInput[readoutOnly="true"] { background:#f3f5f6; border:1px solid #b8c0c6; border-radius:3px; }
    #dynamicInput[readoutOnly="true"] #dynamicAlignmentReadout { color:#1f2428; border:none; padding:1px 4px; }
    #dynamicInput QLineEdit { color:#edf3f7; background:#283039; border:1px solid #465562; border-radius:3px; min-height:18px; padding:0 5px; selection-background-color:@fill@; }
    #dynamicInput QLineEdit[live="true"] { color:#93a1ad; }
    #dynamicInput QLineEdit[locked="true"] { color:#ffe5c4; background:#624422; border-color:#895c28; font-weight:600; }
    #dynamicInput QLineEdit:focus { border:1px solid @strong@; }
    QMenu { background:#333b44; color:#e6eef4; border:1px solid #495864; border-radius:7px; padding:5px; }
    QMenu::item { padding:5px 24px 5px 24px; border:1px solid transparent; border-radius:4px; margin:1px 0; background:transparent; }
    QMenu::item:disabled { color:#748490; background:transparent; border-color:transparent; }
    QMenu::item:selected { background:#624422; color:#fff8f0; border:1px solid #895c28; }
    QMenu::separator { height:1px; background:#414e5a; margin:5px 8px; }
    QMenu::icon { padding-left:6px; }
    QMenu::indicator { width:13px; height:13px; left:6px; border-radius:3px; border:1px solid #576673; background:#2a3238; }
    QMenu::indicator:checked { background:@fill@; border-color:@strong@; }
    QMenu::indicator:exclusive:checked { border-radius:6px; background:@strong@; border:3px solid #624422; }
    QToolTip { background:#333b44; color:#edf3f7; border:1px solid #4b5966; border-radius:5px; padding:4px 8px; }
  )") + QtInputSubcontrolStyle(true) + QtTabCloseButtonStyle(true) + QtCheckBoxIndicatorStyle(true), true));
  }
}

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
    QMainWindow::separator { background:#b9bdc3; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:#c7cbd0; border-left:1px solid #f7f8f9; border-right:1px solid #9fa5ac; border-top:1px solid #f7f8f9; border-bottom:1px solid #9fa5ac; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:#e5e7ea; }
    QToolBar#ribbonBar { border-bottom:2px solid #b7bcc3; }
    #editorTitleBar { background:#e3e5e8; border-bottom:1px solid #a9adb4; }
    #windowBrandTitle { color:#202b36; font-size:13px; font-weight:600; background:transparent; }
    #ribbonBar { background:#eceef0; border-top:1px solid #c4c8ce; border-bottom:1px solid #b6bbc2; }
    QToolButton { border:1px solid transparent; border-radius:0; padding:1px 4px; }
    QToolButton:hover { background:@hoverTint@; border-color:@edge@; }
    QToolButton:pressed, QToolButton:checked { background:@tint@; border-color:@edge@; }
    QToolButton:focus { border:1px solid @strong@; }
    #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
    #ribbon::pane { border:1px solid #afb4bc; border-radius:5px; background:#e9ebee; }
    #ribbon QToolButton, #ribbonSharedLayers QToolButton { font-size:11px; padding:0 2px; }
    #ribbon QComboBox, #ribbon QAbstractSpinBox, #ribbonSharedLayers QComboBox { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton::menu-indicator, #ribbonSharedLayers QToolButton::menu-indicator { width:8px; height:8px; }
    #statusAnnotationScale { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton[popupMode="1"] { padding-right:16px; }
    #ribbon QToolButton::menu-button { border:0; width:12px; }
    #ribbonTabMenu { border:1px solid #b0b5bd; padding:0 8px; }
    #ribbon QWidget[ribbonPanel="true"] { border-right:1px solid #b9bec5; }
    #ribbonSharedLayers { background:#e9ebee; border:1px solid #afb4bc; border-radius:5px; }
    #ribbonSharedLayers QWidget[ribbonPanel="true"] { background:transparent; border:0; }
    #ribbonPanelLabel { color:#555e69; font-size:10px; border-top:1px solid #d2d5da; padding-top:0; }
    #ribbon QTabBar::tab { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #f1f3f5,stop:1 #dce0e5); color:#30353b; border:1px solid #b0b5bd; border-radius:5px 5px 0 0; padding:0 9px; margin:1px 1px 0 0; }
    #ribbon QTabBar::tab:selected { background:#f6f7f8; border-bottom:2px solid @strong@; margin-top:0; }
    #ribbon QTabBar::tab:hover:!selected { background:@hoverTint@; border-color:@edge@; }
    QTabBar::tab { background:#dce0e5; color:#30353b; border:1px solid #b0b5bd; border-bottom:2px solid transparent; padding:2px 10px; margin-right:1px; }
    QTabBar::tab:selected { background:#f6f7f8; border-bottom-color:@strong@; }
    QTabBar::tab:hover:!selected { background:@hoverTint@; }
    QTabWidget::pane { border:1px solid #b5bac2; background:#f6f7f8; }
    #drawingTabs::tab { padding:1px 8px; }
    #toolspaceTabs QTabBar::tab { padding:2px 7px; }
    #drawingTabRow { background:#d5d8dc; border-top:1px solid #a9adb4; border-bottom:1px solid #a9adb4; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:#394752; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:#20262d; background:#b5bec7; }
    QToolButton#drawingTabNew { color:#505860; font-size:14px; font-weight:600; border:0; padding:0; margin-left:2px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:#e8eaed; border-radius:3px; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock, QLabel#viewportObjectHoverCard { background:#e9ebee; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock { border:1px solid #a9afb8; border-top-color:#ffffff; border-left-color:#f7f8f9; border-radius:5px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #eef0f3,stop:1 #c6cbd2); border:1px solid #a9afb8; padding:2px 6px; color:#30363f; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title { border-radius:5px 5px 0 0; }
    QTreeView { background:white; border:1px solid #b3b8bf; outline:0; }
    QTreeView::item { min-height:18px; padding:0 2px; }
    QTreeView::item:selected { background:@tint@; color:#202020; }
    QHeaderView::section { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #f6f7f9,stop:1 #d9dde3); border:0; border-right:1px solid #b5bac2; border-bottom:1px solid #a9afb8; padding:2px 5px; color:#333b46; }
    QLineEdit, QComboBox, QAbstractSpinBox, QPlainTextEdit, QTableWidget { background:white; color:#202020; border:1px solid #aeb4bc; border-radius:3px; padding:1px 5px; min-height:18px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTableWidget:focus { border:1px solid @strong@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled { background:#eceef0; color:#646a70; border-color:#c3c8ce; }
    QPushButton { background:#e4e6e9; color:#202b36; border:1px solid #b4bac1; border-radius:3px; padding:3px 10px; }
    QPushButton#settingsOk { background:@fill@; color:white; border-color:@strong@; font-weight:600; }
    QPushButton#settingsOk:hover { background:@fillHover@; }
    QPushButton:hover { background:@hoverTint@; border-color:@edge@; }
    QPushButton:pressed { background:@tint@; border-color:@strong@; }
    QPushButton:disabled { background:#eff0f2; color:#5f6871; border-color:#b8c0c7; }
    QCheckBox, QRadioButton { color:#30353b; spacing:5px; }
    QScrollBar:vertical { background:#d5d9de; width:11px; margin:0; }
    QScrollBar::handle:vertical { background:#7f8993; min-height:28px; border-radius:3px; margin:2px; }
    QScrollBar::handle:vertical:hover { background:#616d78; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
    QScrollBar:horizontal { background:#d5d9de; height:11px; margin:0; }
    QScrollBar::handle:horizontal { background:#7f8993; min-width:28px; border-radius:3px; margin:2px; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }
    QStatusBar { background:#e0e3e7; border-top:1px solid #a8afb8; padding:0 2px; min-height:24px; }
    QStatusBar::item { border:0; }
    QStatusBar QLabel { color:#30353b; }
    QStatusBar QToolButton[draftingMode="true"] { background:#e4e6e9; border:1px solid #b4bac1; border-radius:3px; padding:0 4px; min-height:16px; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:@tint@; border-color:@strong@; }
    #commandRow { background:#e0e3e7; border:1px solid #8d98a5; border-radius:5px; }
    #commandConsole { background:#f3f4f5; color:#202b36; border:1px solid #b8bec6; border-radius:5px; }
    #commandRecent, #commandHint { background:#f1f2f4; border:1px solid #b8bec6; border-radius:5px; padding:2px 6px; }
    #commandInput { background:white; border:1px solid #aeb4bc; padding:1px 5px; }
    #commandInput:focus { border:1px solid @strong@; }
    #dynamicInput { background:transparent; border:0; }
    #dynamicInput QLabel { color:#30353b; background:transparent; }
    #dynamicInput QLineEdit { color:#202020; background:#ffffff; border:0; border-bottom:1px solid #aeb4bc; border-radius:0; min-height:18px; padding:1px 4px; selection-background-color:@fill@; }
    #dynamicInput QLineEdit:focus { border:0; border-bottom:2px solid @strong@; }
    QToolTip { background:#fffdf5; color:#202b36; border:1px solid #aeb4bc; padding:2px 5px; }
    QMenu { background:#f7f7f7; border:1px solid #a5abb3; padding:2px; }
    QMenu::item { padding:2px 20px 2px 22px; }
    QMenu::item:disabled { color:#5f6871; }
    QMenu::item:selected { background:@tint@; color:#202020; }
  )") + QtInputSubcontrolStyle(false) + QtTabCloseButtonStyle(false) + QtCheckBoxIndicatorStyle(false), false));
  } else {
  // Graphite surfaces with topo-line amber interaction states (REQ-436); see QtAccent.hpp.
  QPalette palette(QColor("#1c2024"));
  palette.setColor(QPalette::Window, QColor("#1c2024"));
  palette.setColor(QPalette::WindowText, QColor("#f0f5fa"));
  palette.setColor(QPalette::Base, QColor("#14181b"));
  palette.setColor(QPalette::AlternateBase, QColor("#242a2f"));
  palette.setColor(QPalette::Text, QColor("#f0f5fa"));
  palette.setColor(QPalette::Light, QColor("#515a61"));
  palette.setColor(QPalette::Midlight, QColor("#3a4248"));
  palette.setColor(QPalette::Mid, QColor("#30373d"));
  palette.setColor(QPalette::Dark, QColor("#111416"));
  palette.setColor(QPalette::Shadow, QColor("#0c0e10"));
  palette.setColor(QPalette::PlaceholderText, QColor("#a5afb6"));
  palette.setColor(QPalette::Button, QColor("#2a3035"));
  palette.setColor(QPalette::ButtonText, QColor("#f0f5fa"));
  palette.setColor(QPalette::Highlight, QColor(QtAccentFor(true).fill));
  palette.setColor(QPalette::HighlightedText, Qt::white);
  palette.setColor(QPalette::Link, QColor(QtAccentFor(true).link));
  palette.setColor(QPalette::ToolTipBase, QColor("#292f34"));
  palette.setColor(QPalette::ToolTipText, QColor("#f2f6fa"));
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#92a6b5"));
  palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor("#343b40"));
  palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor("#92a6b5"));
  app.setPalette(palette);
  app.setStyleSheet(QtApplyAccent(QString::fromLatin1(R"(
    QMainWindow::separator { background:#343b40; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:#30373d; border-left:1px solid #626b71; border-right:1px solid #111416; border-top:1px solid #626b71; border-bottom:1px solid #111416; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:#15191c; }
    #editorTitleBar { background:#171b1e; border-bottom:1px solid #30373c; }
    #windowBrandTitle { color:#f4f8fc; font-size:13px; font-weight:600; background:transparent; }
    #applicationMenu { background:@fill@; border:1px solid @strong@; border-radius:5px; padding:1px; }
    #applicationMenu:hover { background:@fillHover@; }
    #editorTitleBar QToolButton { color:#eaf4fb; border:1px solid transparent; border-radius:5px; padding:2px 4px; }
    #editorTitleBar QToolButton:hover { background:#30383d; border-color:@edge@; }
    #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
    QToolButton { border:1px solid transparent; border-radius:4px; padding:1px 4px; }
    QToolButton:hover { background:#30383d; border-color:@edge@; }
    QToolButton:pressed, QToolButton:checked { background:@tint@; border-color:@strong@; }
    #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
    #ribbonBar { background:#191d20; border-top:1px solid #30373c; border-bottom:2px solid #41494e; }
    #ribbon::pane { border:1px solid #363e43; border-radius:5px; background:#202529; }
    #ribbon QToolButton, #ribbonSharedLayers QToolButton { font-size:11px; padding:0 2px; border-radius:4px; }
    #ribbon QComboBox, #ribbon QAbstractSpinBox, #ribbonSharedLayers QComboBox { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton::menu-indicator, #ribbonSharedLayers QToolButton::menu-indicator { width:8px; height:8px; }
    #statusAnnotationScale { font-size:11px; padding:0 4px; min-height:14px; }
    #ribbon QToolButton[popupMode="1"] { padding-right:16px; }
    #ribbon QToolButton::menu-button { border:0; width:12px; }
    #ribbonTabMenu { border:1px solid #353d42; padding:0 8px; }
    #ribbon QToolButton:hover { background:#343c41; border-color:@edge@; }
    #ribbon QToolButton:pressed, #ribbon QToolButton:checked { background:@tint@; border-color:@strong@; }
    #ribbon QWidget[ribbonPanel="true"] { border-right:1px solid #3a4247; }
    #ribbonSharedLayers { background:#202529; border:1px solid #363e43; border-radius:5px; }
    #ribbonSharedLayers QWidget[ribbonPanel="true"] { background:transparent; border:0; }
    #ribbonPanelLabel { color:#b5c0c5; font-size:10px; border-top:1px solid #3a4247; padding-top:0; }
    QTabWidget::pane { border:1px solid #3a4247; background:#22272b; }
    #ribbon QTabBar::tab { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #30373c,stop:1 #1b2023); color:#dce2e5; border:1px solid #41494e; border-radius:5px 5px 0 0; padding:0 9px; margin:1px 1px 0 0; }
    #ribbon QTabBar::tab:selected { background:#2a3035; color:#f4f7f8; border-bottom:2px solid @strong@; margin-top:0; }
    #ribbon QTabBar::tab:hover:!selected { background:#30373c; border-color:@edge@; }
    QTabBar::tab { background:#1b2023; color:#dce2e5; border:1px solid #353d42; border-bottom:2px solid transparent; padding:2px 10px; margin-right:1px; }
    QTabBar::tab:selected { background:#2a3035; color:#f4f7f8; border-bottom:2px solid @strong@; }
    QTabBar::tab:hover:!selected { background:#30373c; }
    #toolspaceTabs QTabBar::tab { padding:2px 7px; }
    #drawingTabRow { background:#171a1d; border-top:1px solid #2f363b; border-bottom:1px solid #2f363b; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:#e0e7ec; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:white; background:#667681; }
    QToolButton#drawingTabNew { color:#b5c0c5; font-size:14px; font-weight:600; border:0; padding:0; margin-left:4px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:#2e3439; border-radius:3px; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget, QLabel#viewportObjectHoverCard { background:#1c2024; }
    QDockWidget { border:1px solid #353d42; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock { border:1px solid #41494e; border-top-color:#626b71; border-left-color:#515a61; border-radius:5px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #30373c,stop:1 #24292d); border:0; border-bottom:1px solid #41494e; padding:1px 5px; color:#edf1f3; font-weight:600; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title { border-radius:5px 5px 0 0; }
    QTreeView { background:#171b1e; alternate-background-color:#202529; border:1px solid #353d42; outline:0; }
    QTreeView::item { min-height:18px; padding:0 2px; }
    QTreeView::item:selected { background:@tint@; color:#fff8f0; border-left:2px solid @strong@; }
    QHeaderView::section { background:#292f34; border:0; border-right:1px solid #3a4247; border-bottom:1px solid #3a4247; padding:2px 5px; color:#dce2e5; }
    QLineEdit, QComboBox, QAbstractSpinBox, QPlainTextEdit, QTableWidget { background:#15191c; color:#edf1f3; border:1px solid #424b51; border-radius:3px; padding:1px 5px; min-height:18px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTableWidget:focus { border:1px solid @strong@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled { background:#202529; color:#99a4aa; border-color:#353d42; }
    QPushButton { background:#2a3035; color:#eaf0f2; border:1px solid #41494e; border-radius:3px; padding:3px 10px; }
    QPushButton#settingsOk { background:@fill@; color:white; border-color:@strong@; font-weight:600; }
    QPushButton#settingsOk:hover { background:@fillHover@; }
    QPushButton:disabled { background:#202529; color:#829097; border-color:#30383d; }
    QPushButton:hover { background:#343c41; border-color:@edge@; }
    QPushButton:pressed { background:@tint@; border-color:@strong@; }
    QRadioButton { color:#dceaf2; spacing:5px; }
    QRadioButton::indicator { width:14px; height:14px; border:1px solid #5b666d; border-radius:7px; background:#1c2024; }
    QRadioButton::indicator:checked { width:8px; height:8px; border:4px solid @strong@; background:#fff4e5; }
    QScrollBar:vertical { background:#252b2f; width:11px; margin:0; }
    QScrollBar::handle:vertical { background:#687780; min-height:28px; border-radius:3px; margin:2px; }
    QScrollBar::handle:vertical:hover { background:#89979e; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
    QScrollBar:horizontal { background:#252b2f; height:11px; margin:0; }
    QScrollBar::handle:horizontal { background:#687780; min-width:28px; border-radius:3px; margin:2px; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }
    QStatusBar { background:#191d20; border-top:1px solid #353d42; padding:0 2px; min-height:24px; }
    QStatusBar::item { border:0; }
    QStatusBar QToolButton[draftingMode="true"] { background:#2a3035; border:1px solid #41494e; border-radius:4px; padding:0 4px; min-height:16px; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:@tint@; border-color:@strong@; }
    #commandRow { background:#22272b; border:1px solid #41494e; border-radius:5px; }
    #commandConsole { background:#202529; color:#e8eef9; border:1px solid #41494e; border-radius:5px; }
    #commandRecent, #commandHint { background:#292f34; border:1px solid #41494e; padding:2px 6px; border-radius:5px; }
    #commandInput { background:#15191c; color:#edf1f3; border:1px solid #424b51; border-radius:5px; padding:1px 5px; }
    #commandInput:focus { border:1px solid @strong@; }
    #dynamicInput { background:transparent; border:0; }
    #dynamicInput QLabel { color:#dce2e5; background:transparent; }
    #dynamicInput QLineEdit { color:#f1f4f5; background:#30373c; border:0; border-bottom:1px solid #4c575d; border-radius:0; min-height:18px; padding:1px 4px; selection-background-color:@fill@; }
    #dynamicInput QLineEdit:focus { border:0; border-bottom:2px solid @strong@; }
    QMenu { background:#252b2f; color:#edf1f3; border:1px solid #454e53; padding:3px; }
    QMenu::item { padding:2px 20px 2px 22px; }
    QMenu::item:disabled { color:#89979a; }
    QMenu::item:selected { background:@tint@; color:#ffffff; }
    QToolTip { background:#292f34; color:#f2f6fa; border:1px solid #515c62; padding:2px 5px; }
  )") + QtInputSubcontrolStyle(true) + QtTabCloseButtonStyle(true) + QtCheckBoxIndicatorStyle(true), true));
  }
}

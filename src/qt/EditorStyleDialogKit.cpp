// Shared look and property-grid helpers for the Civil 3D-style style dialogs (Label Style Composer,
// Point Style).
#include "EditorStyleDialogKit.hpp"

#include "EditorWindow.hpp"
#include "QtAccent.hpp"

#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QPainter>
#include <QPushButton>
#include <QTreeWidget>

namespace styledialog {

bool IsDarkTheme() { return !qApp->property("cadLightTheme").toBool(); }

std::string NormalizeColorDisplay(const std::string& storage) {
  if (storage.empty() || storage == "ByBlock" || storage == "BYBLOCK") return "BYBLOCK";
  if (storage == "ByLayer" || storage == "BYLAYER") return "BYLAYER";
  return storage;
}

QPixmap ColorSwatchPixmap(const std::string& storage, const QColor& fallback) {
  QPixmap pm(13, 13);
  pm.fill(Qt::transparent);
  QColor c = fallback;
  EditorWindow::CadColorOf(storage, &c);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setBrush(c);
  p.setPen(QPen(QColor(115, 124, 136), 1.0));
  p.drawRoundedRect(QRectF(0.5, 0.5, 12.0, 12.0), 2.0, 2.0);
  return pm;
}

QString StyleDialogStylesheet(bool dark) {
  const QString base = dark ? QStringLiteral(R"(
    QDialog[gsStyleDialog="true"] {
      background: #1a1f24;
      color: #e4eaf0;
    }
    QTabWidget[gsStyleDialog="true"]::pane {
      border: 1px solid #2f3740;
      border-radius: 5px;
      background: #1e242a;
      top: -1px;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab {
      background: #1a1f24;
      color: #9aa7b4;
      border: 1px solid #2b333c;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:hover:!selected {
      color: #dce4ec;
      background: #232a31;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:selected {
      background: #1e242a;
      color: #f3f7fa;
      border-color: #2f3740;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: #1a2026;
      border: 1px solid #2d353e;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: #222931;
      border: none;
      border-bottom: 1px solid #2d353e;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: #191f25;
      border: none;
      border-top: 1px solid #2a313a;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: #dce4ec;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: #b7c4d0;
      background: #2a323c;
      border: 1px solid #39434f;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: #8b99a7;
      font-size: 11px;
    }
    QTreeWidget[gsStyleDialog="true"] {
      background: #191e24;
      border: 1px solid #2d353e;
      border-radius: 5px;
      outline: none;
      color: #dce4ec;
      show-decoration-selected: 0;
    }
    QTreeWidget[gsStyleDialog="true"]::item {
      border-bottom: 1px solid #232a32;
      padding: 2px 4px;
    }
    QTreeWidget[gsStyleDialog="true"]::item:hover {
      background: #1f262e;
    }
    QTreeWidget[gsStyleDialog="true"] QHeaderView::section {
      background: #222931;
      color: #a9b6c3;
      border: none;
      border-right: 1px solid #2e3640;
      border-bottom: 1px solid #2f3740;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: #151a1f;
      color: #e6ecf2;
      border: 1px solid #333c46;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QLineEdit:hover, QComboBox:hover, QDoubleSpinBox:hover, QPlainTextEdit:hover {
      border-color: #4a5664;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
      background: #12171c;
    }
    QLineEdit:disabled, QComboBox:disabled, QDoubleSpinBox:disabled, QPlainTextEdit:disabled {
      color: #707c88;
      background: #1a2026;
      border-color: #293038;
    }
    QToolButton#lscToolBtn {
      background: #222931;
      border: 1px solid #343d48;
      border-radius: 4px;
      padding: 0px;
    }
    QToolButton#lscToolBtn:hover:enabled {
      background: #2c3540;
      border-color: @edge@;
    }
    QToolButton#lscToolBtn:pressed:enabled {
      background: @tint@;
      border-color: @strong@;
    }
    QToolButton#lscToolBtn:disabled {
      background: #1b2026;
      border-color: #272e36;
    }
    QToolButton#lscCompContentsPicker {
      background: #242b33;
      color: #dce4ec;
      border: 1px solid #36404b;
      border-radius: 4px;
      font-weight: 600;
    }
    QToolButton#lscCompContentsPicker:hover:enabled {
      background: #2f3843;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: #151a1f;
      color: #e6ecf2;
      border: 1px solid #333c46;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscColorBtn:hover:enabled {
      border-color: @edge@;
      background: #1c2229;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: #ffffff;
      border: 1px solid @strong@;
      border-radius: 4px;
      padding: 5px 18px;
      font-weight: 600;
      min-width: 78px;
    }
    QPushButton#lscOkButton:hover:enabled, QPushButton#tceOkButton:hover:enabled {
      background: @fillHover@;
    }
    QPushButton#lscOkButton:disabled {
      background: #3a342c;
      border-color: #4a4339;
      color: #888078;
    }
    QPushButton#lscCancelButton, QPushButton#lscApplyButton, QPushButton#tceCancelButton, QPushButton#tceInsertButton {
      background: #242b33;
      color: #e2e8ef;
      border: 1px solid #38424d;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QPushButton#lscCancelButton:hover:enabled, QPushButton#lscApplyButton:hover:enabled,
    QPushButton#tceCancelButton:hover:enabled, QPushButton#tceInsertButton:hover:enabled {
      background: #2e3741;
      border-color: @edge@;
    }
    QPushButton#lscApplyButton:disabled {
      color: #6a7581;
      background: #1d2228;
      border-color: #293038;
    }
    QFrame#lscDivider {
      background: #2d353e;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
    QSplitter::handle:horizontal:hover {
      background: #2a323b;
      border-radius: 3px;
    }
  )") : QStringLiteral(R"(
    QDialog[gsStyleDialog="true"] {
      background: #f4f6f9;
      color: #1f262e;
    }
    QTabWidget[gsStyleDialog="true"]::pane {
      border: 1px solid #cfd6df;
      border-radius: 5px;
      background: #ffffff;
      top: -1px;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab {
      background: #ebeff4;
      color: #4f5c69;
      border: 1px solid #cfd6df;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:selected {
      background: #ffffff;
      color: #1c232b;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: #ffffff;
      border: 1px solid #d0d7e0;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: #f1f4f8;
      border: none;
      border-bottom: 1px solid #d0d7e0;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: #f6f8fb;
      border: none;
      border-top: 1px solid #dce2ea;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: #212932;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: #495664;
      background: #e3e8ef;
      border: 1px solid #cbd3dd;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: #5e6b78;
      font-size: 11px;
    }
    QTreeWidget[gsStyleDialog="true"] {
      background: #ffffff;
      border: 1px solid #d0d7e0;
      border-radius: 5px;
      outline: none;
      color: #1f262e;
      show-decoration-selected: 0;
    }
    QTreeWidget[gsStyleDialog="true"]::item {
      border-bottom: 1px solid #eef2f6;
      padding: 2px 4px;
    }
    QTreeWidget[gsStyleDialog="true"] QHeaderView::section {
      background: #f1f4f8;
      color: #4f5c69;
      border: none;
      border-right: 1px solid #d8dfe7;
      border-bottom: 1px solid #cfd6df;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: #ffffff;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
    }
    QToolButton#lscToolBtn, QToolButton#lscCompContentsPicker {
      background: #f2f5f8;
      color: #212932;
      border: 1px solid #c5ced8;
      border-radius: 4px;
    }
    QToolButton#lscToolBtn:hover:enabled, QToolButton#lscCompContentsPicker:hover:enabled {
      background: @hoverTint@;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: #ffffff;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: #ffffff;
      border: 1px solid @strong@;
      border-radius: 4px;
      padding: 5px 18px;
      font-weight: 600;
      min-width: 78px;
    }
    QPushButton#lscOkButton:hover:enabled, QPushButton#tceOkButton:hover:enabled {
      background: @fillHover@;
    }
    QPushButton#lscCancelButton, QPushButton#lscApplyButton, QPushButton#tceCancelButton, QPushButton#tceInsertButton {
      background: #f2f5f8;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QFrame#lscDivider {
      background: #d0d7e0;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
  )");
  return QtApplyAccent(base, dark) + "\n" + QtInputSubcontrolStyle(dark);
}

QTreeWidget* MakePropertyTree(QWidget* parent, const char* objectName) {
  auto* tree = new QTreeWidget(parent);
  tree->setObjectName(QString::fromLatin1(objectName));
  tree->setProperty("gsStyleDialog", true);
  tree->setColumnCount(2);
  tree->setHeaderLabels({QStringLiteral("Property"), QStringLiteral("Value")});
  tree->setRootIsDecorated(true);
  tree->setAlternatingRowColors(false);
  tree->setSelectionMode(QAbstractItemView::NoSelection);
  tree->setFocusPolicy(Qt::NoFocus);
  tree->setIndentation(16);
  tree->header()->setStretchLastSection(true);
  tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  tree->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  tree->setColumnWidth(0, 178);
  return tree;
}

QTreeWidgetItem* AddCategoryRow(QTreeWidget* tree, const QString& title, bool dark) {
  auto* cat = new QTreeWidgetItem(tree, {title, QString()});
  cat->setFirstColumnSpanned(true);
  QFont f = cat->font(0);
  f.setBold(true);
  cat->setFont(0, f);
  cat->setBackground(0, dark ? QColor(36, 43, 52) : QColor(238, 242, 247));
  cat->setForeground(0, dark ? QColor(238, 243, 248) : QColor(30, 38, 48));
  cat->setSizeHint(0, QSize(0, 28));
  cat->setExpanded(true);
  cat->setFlags(Qt::ItemIsEnabled);
  return cat;
}

QTreeWidgetItem* AddPropRow(QTreeWidgetItem* category, const QString& label, QWidget* editor) {
  auto* row = new QTreeWidgetItem(category, {label, QString()});
  row->setFlags(Qt::ItemIsEnabled);
  row->setSizeHint(0, QSize(0, 32));
  row->setSizeHint(1, QSize(0, 32));
  if (editor != nullptr) {
    auto* cell = new QWidget(category->treeWidget());
    auto* lay = new QHBoxLayout(cell);
    lay->setContentsMargins(4, 3, 6, 3);
    lay->setSpacing(0);
    editor->setMinimumHeight(25);
    editor->setMaximumHeight(25);
    lay->addWidget(editor, 1);
    category->treeWidget()->setItemWidget(row, 1, cell);
  }
  return row;
}

void SetComboByTextInsensitive(QComboBox* combo, const std::string& text) {
  const QString q = QString::fromUtf8(text.c_str());
  for (int i = 0; i < combo->count(); ++i) {
    if (combo->itemText(i).compare(q, Qt::CaseInsensitive) == 0) {
      combo->setCurrentIndex(i);
      return;
    }
  }
  if (combo->isEditable()) combo->setCurrentText(q);
}

void UpdateColorButton(QPushButton* button, const std::string& storage) {
  button->setIcon(QIcon(ColorSwatchPixmap(storage)));
  button->setIconSize(QSize(13, 13));
  button->setText(QStringLiteral("  ") + QString::fromUtf8(NormalizeColorDisplay(storage).c_str()));
}

}  // namespace styledialog

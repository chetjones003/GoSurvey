// Shared look and property-grid helpers for the Civil 3D-style style dialogs (Label Style Composer,
// Point Style).
#include "EditorStyleDialogKit.hpp"

#include "EditorWindow.hpp"
#include "QtTheme.hpp"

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
  return QtApplyTheme(dark ? QStringLiteral(R"(
    QDialog[gsStyleDialog="true"] {
      background: @n3@;
      color: @n18@;
    }
    QTabWidget[gsStyleDialog="true"]::pane {
      border: 1px solid @n5@;
      border-radius: 5px;
      background: @n4@;
      top: -1px;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab {
      background: @n3@;
      color: @n13@;
      border: 1px solid @n5@;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:hover:!selected {
      color: @n18@;
      background: @n4@;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:selected {
      background: @n4@;
      color: @n19@;
      border-color: @n5@;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: @n3@;
      border: 1px solid @n5@;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: @n4@;
      border: none;
      border-bottom: 1px solid @n5@;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: @n3@;
      border: none;
      border-top: 1px solid @n5@;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: @n18@;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: @n15@;
      background: @n5@;
      border: 1px solid @n6@;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: @n12@;
      font-size: 11px;
    }
    QTreeWidget[gsStyleDialog="true"] {
      background: @n3@;
      border: 1px solid @n5@;
      border-radius: 5px;
      outline: none;
      color: @n18@;
      show-decoration-selected: 0;
    }
    QTreeWidget[gsStyleDialog="true"]::item {
      border-bottom: 1px solid @n4@;
      padding: 2px 4px;
    }
    QTreeWidget[gsStyleDialog="true"]::item:hover {
      background: @n4@;
    }
    QTreeWidget[gsStyleDialog="true"] QHeaderView::section {
      background: @n4@;
      color: @n14@;
      border: none;
      border-right: 1px solid @n5@;
      border-bottom: 1px solid @n5@;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: @n3@;
      color: @n18@;
      border: 1px solid @n6@;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: @n20@;
    }
    QLineEdit:hover, QComboBox:hover, QDoubleSpinBox:hover, QPlainTextEdit:hover {
      border-color: @n7@;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
      background: @n2@;
    }
    QLineEdit:disabled, QComboBox:disabled, QDoubleSpinBox:disabled, QPlainTextEdit:disabled {
      color: @n11@;
      background: @n3@;
      border-color: @n5@;
    }
    QToolButton#lscToolBtn {
      background: @n4@;
      border: 1px solid @n6@;
      border-radius: 4px;
      padding: 0px;
    }
    QToolButton#lscToolBtn:hover:enabled {
      background: @n5@;
      border-color: @edge@;
    }
    QToolButton#lscToolBtn:pressed:enabled {
      background: @tint@;
      border-color: @strong@;
    }
    QToolButton#lscToolBtn:disabled {
      background: @n3@;
      border-color: @n4@;
    }
    QToolButton#lscCompContentsPicker {
      background: @n4@;
      color: @n18@;
      border: 1px solid @n6@;
      border-radius: 4px;
      font-weight: 600;
    }
    QToolButton#lscCompContentsPicker:hover:enabled {
      background: @n5@;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: @n3@;
      color: @n18@;
      border: 1px solid @n6@;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscColorBtn:hover:enabled {
      border-color: @edge@;
      background: @n4@;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: @n20@;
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
      background: #574e42;
      border-color: #61584b;
      color: #a89f95;
    }
    QPushButton#lscCancelButton, QPushButton#lscApplyButton, QPushButton#tceCancelButton, QPushButton#tceInsertButton {
      background: @n4@;
      color: @n18@;
      border: 1px solid @n6@;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QPushButton#lscCancelButton:hover:enabled, QPushButton#lscApplyButton:hover:enabled,
    QPushButton#tceCancelButton:hover:enabled, QPushButton#tceInsertButton:hover:enabled {
      background: @n5@;
      border-color: @edge@;
    }
    QPushButton#lscApplyButton:disabled {
      color: @n11@;
      background: @n3@;
      border-color: @n5@;
    }
    QFrame#lscDivider {
      background: @n5@;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
    QSplitter::handle:horizontal:hover {
      background: @n5@;
      border-radius: 3px;
    }
  )") : QStringLiteral(R"(
    QDialog[gsStyleDialog="true"] {
      background: @n2@;
      color: @n19@;
    }
    QTabWidget[gsStyleDialog="true"]::pane {
      border: 1px solid @n4@;
      border-radius: 5px;
      background: @n1@;
      top: -1px;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab {
      background: @n2@;
      color: @n14@;
      border: 1px solid @n4@;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget[gsStyleDialog="true"] QTabBar::tab:selected {
      background: @n1@;
      color: @n19@;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: @n1@;
      border: 1px solid @n4@;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: @n2@;
      border: none;
      border-bottom: 1px solid @n4@;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: @n2@;
      border: none;
      border-top: 1px solid @n3@;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: @n19@;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: @n15@;
      background: @n3@;
      border: 1px solid @n4@;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: @n13@;
      font-size: 11px;
    }
    QTreeWidget[gsStyleDialog="true"] {
      background: @n1@;
      border: 1px solid @n4@;
      border-radius: 5px;
      outline: none;
      color: @n19@;
      show-decoration-selected: 0;
    }
    QTreeWidget[gsStyleDialog="true"]::item {
      border-bottom: 1px solid @n2@;
      padding: 2px 4px;
    }
    QTreeWidget[gsStyleDialog="true"] QHeaderView::section {
      background: @n2@;
      color: @n14@;
      border: none;
      border-right: 1px solid @n3@;
      border-bottom: 1px solid @n4@;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: @n1@;
      color: @n19@;
      border: 1px solid @n5@;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: @n1@;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
    }
    QToolButton#lscToolBtn, QToolButton#lscCompContentsPicker {
      background: @n2@;
      color: @n19@;
      border: 1px solid @n5@;
      border-radius: 4px;
    }
    QToolButton#lscToolBtn:hover:enabled, QToolButton#lscCompContentsPicker:hover:enabled {
      background: @hoverTint@;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: @n1@;
      color: @n19@;
      border: 1px solid @n5@;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: @n1@;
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
      background: @n2@;
      color: @n19@;
      border: 1px solid @n5@;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QFrame#lscDivider {
      background: @n4@;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
  )"), dark) + "\n" + QtInputSubcontrolStyle(dark);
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
  cat->setBackground(0, dark ? QColor(57, 68, 82) : QColor(238, 242, 247));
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

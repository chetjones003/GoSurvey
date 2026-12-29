#pragma once

// What the windows of the Point Cloud tab's tools share (issue #1953): they stay open beside the drawing while it is worked in.
#include <QBoxLayout>
#include <QClipboard>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <utility>

template <class Box, class Value>
void Show(Box* box, Value value) {
  const QSignalBlocker block(box);
  box->setValue(value);
}

/// A small window beside the drawing that leaves the keyboard to it.
class ToolWindow : public QDialog {
 public:
  ToolWindow(QWidget* parent, const QString& name, const QString& title) : QDialog(parent) {
    setObjectName(name);
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_ShowWithoutActivating);
    root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);
  }

 protected:
  QPushButton* button(QBoxLayout* row, const char* name, const QString& label, const QString& tip, std::function<void()> clicked) {
    auto* b = new QPushButton(label, this);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAutoDefault(false);
    row->addWidget(b);
    connect(b, &QPushButton::clicked, this, std::move(clicked));
    return b;
  }
  QDoubleSpinBox* number(const char* name, double low, double high, const QString& tip) {
    auto* box = new QDoubleSpinBox(this);
    box->setObjectName(name);
    box->setRange(low, high);
    box->setDecimals(3);
    box->setKeyboardTracking(false);
    box->setToolTip(tip);
    return box;
  }
  QDoubleSpinBox* length(const char* name, const QString& tip) {
    QDoubleSpinBox* box = number(name, 0.001, 1.0e6, tip);
    box->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    return box;
  }
  static QString Plain(double length) { return QString::number(length, 'g', 10); }
  QTreeWidget* tree(const char* name, int columns) {
    auto* t = new QTreeWidget(this);
    t->setObjectName(name);
    t->setColumnCount(columns);
    t->setRootIsDecorated(false);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->setFocusPolicy(Qt::NoFocus);
    t->setWordWrap(true);
    t->header()->setStretchLastSection(true);
    t->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    return t;
  }

  /// Makes each line of a report of two columns as high as its text needs: a tree does not do that by itself.
  static void WrapReport(QTreeWidget* report) {
    constexpr int kMargins = 12;
    report->doItemsLayout();
    const int width = report->viewport()->width() - report->columnWidth(0) - kMargins;
    for (int i = 0; i < report->topLevelItemCount(); ++i) {
      QTreeWidgetItem* item = report->topLevelItem(i);
      const QRect text = report->fontMetrics().boundingRect(QRect(0, 0, std::max(width, 40), 10000), Qt::TextWordWrap, item->text(1));
      item->setSizeHint(1, QSize(0, text.height() + kMargins));
    }
  }

  /// Shows \p used, the length used last, when it is not what it was: after a typed command, or in another drawing. What is
  /// being set in the box stays otherwise.
  static void Follow(QDoubleSpinBox* box, double used) {
    if (box->property("used").toDouble() == used) return;
    box->setProperty("used", used);
    Show(box, used);
  }
  /// Copies the titles and rows of \p tables, to paste into a spreadsheet.
  static void Copy(std::initializer_list<const QTreeWidget*> tables) {
    QStringList lines;
    for (const QTreeWidget* table : tables) {
      const auto line = [&](const QTreeWidgetItem* item) {
        QStringList cells;
        for (int c = 0; c < table->columnCount(); ++c) cells.push_back(item->text(c));
        lines.push_back(cells.join('\t'));
      };
      line(table->headerItem());
      for (int i = 0; i < table->topLevelItemCount(); ++i) line(table->topLevelItem(i));
    }
    QGuiApplication::clipboard()->setText(lines.join('\n'));
  }

  QVBoxLayout* root;
};

/// In the corner of the drawing, out of the way of the next click. One the user has moved stays there.
inline void ShowBesideDrawing(QDialog* window, const QWidget* drawing) {
  if (!window->isVisible()) window->move(drawing->mapToGlobal(QPoint(12, 12)));
  window->show();
}

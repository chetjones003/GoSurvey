#pragma once

// Shared look and property-grid helpers for the Civil 3D-style style dialogs (Label Style Composer,
// Point Style). A dialog, its QTabWidget and its property trees opt into the shared stylesheet with
// the dynamic property `gsStyleDialog = true` (MakePropertyTree sets it on the trees it makes).

#include <QColor>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPixmap>
#include <QString>
#include <QTimer>

#include <string>

class QComboBox;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace styledialog {

bool IsDarkTheme();

/// "ByBlock"/"ByLayer" storage shown the way Civil 3D shows it (BYBLOCK / BYLAYER).
std::string NormalizeColorDisplay(const std::string& storage);

QPixmap ColorSwatchPixmap(const std::string& storage, const QColor& fallback = QColor(232, 236, 242));

QString StyleDialogStylesheet(bool dark);

/// Two-column Property / Value tree, the layout of Civil 3D's style property grids.
QTreeWidget* MakePropertyTree(QWidget* parent, const char* objectName);
QTreeWidgetItem* AddCategoryRow(QTreeWidget* tree, const QString& title, bool dark);
QTreeWidgetItem* AddPropRow(QTreeWidgetItem* category, const QString& label, QWidget* editor);

void SetComboByTextInsensitive(QComboBox* combo, const std::string& text);
void UpdateColorButton(QPushButton* button, const std::string& storage);

// Modal dialog that does not close when Escape is pressed (Cancel / X still closes it).
class NoEscDialog : public QDialog {
 public:
  using QDialog::QDialog;

 protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      if (QWidget* focused = focusWidget()) focused->clearFocus();
      event->accept();
      return;
    }
    QDialog::keyPressEvent(event);
  }
};

// Numeric spinbox that immediately selects its full numeric value on click or focus
// so the user can start typing a new number right away.
class SelectAllDoubleSpinBox : public QDoubleSpinBox {
 public:
  explicit SelectAllDoubleSpinBox(QWidget* parent = nullptr) : QDoubleSpinBox(parent) {
    if (QLineEdit* le = lineEdit()) le->installEventFilter(this);
  }

 protected:
  void focusInEvent(QFocusEvent* event) override {
    QDoubleSpinBox::focusInEvent(event);
    if (event->reason() == Qt::MouseFocusReason) {
      m_SelectOnRelease = true;
    } else {
      QTimer::singleShot(0, this, [this] { selectAll(); });
    }
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      clearFocus();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
      interpretText();
      selectAll();
      event->accept();
      return;
    }
    QDoubleSpinBox::keyPressEvent(event);
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == lineEdit()) {
      if (event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && !hasFocus()) m_SelectOnRelease = true;
      } else if (event->type() == QEvent::MouseButtonRelease && m_SelectOnRelease) {
        m_SelectOnRelease = false;
        if (!lineEdit()->hasSelectedText()) selectAll();
      }
    }
    return QDoubleSpinBox::eventFilter(watched, event);
  }

 private:
  bool m_SelectOnRelease = false;
};

}  // namespace styledialog

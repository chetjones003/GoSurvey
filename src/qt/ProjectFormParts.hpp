#pragma once
// The pieces the project forms share (#1931), so New Project, Create Turnover, Share and Open read as one: cards of aligned
// fields, the line under a field, and file names that shorten instead of widening the form.

#include "QtTheme.hpp"

#include <QCompleter>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QStringList>

#include <functional>

class QDialog;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;

namespace projectform {

inline constexpr int kLabelWidth = 84;

/// One line that elides instead of widening the form; the whole text is its tooltip.
class ElidedLabel final : public QLabel {
 public:
  ElidedLabel(const QString& text, Qt::TextElideMode mode, QWidget* parent) : QLabel(text, parent), m_Mode(mode) {
    setTextFormat(Qt::PlainText);
    setMinimumWidth(40);
    setToolTip(text.toHtmlEscaped());
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), m_Mode, contentsRect().width()));
  }

 private:
  Qt::TextElideMode m_Mode;
};

inline QFrame* Card(QWidget* parent) {
  auto* card = new QFrame(parent);
  card->setProperty("card", true);
  return card;
}

inline QGridLayout* FieldGrid(QFrame* card) {
  auto* grid = new QGridLayout(card);
  grid->setContentsMargins(12, 10, 12, 10);
  grid->setHorizontalSpacing(8);
  grid->setVerticalSpacing(6);
  grid->setColumnMinimumWidth(0, kLabelWidth);
  return grid;
}

inline QLabel* Caption(const QString& text, QWidget* field, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setBuddy(field);
  field->setAccessibleName(text);
  return label;
}

/// The line under a field: what is wrong with it, or where its value came from. Takes no room while empty.
inline QLabel* Hint(QWidget* parent) {
  auto* label = new QLabel(parent);
  label->setObjectName("projectFormHint");
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->hide();
  return label;
}

inline void Say(QLabel* label, const QString& text, const char* tone) {
  QtSetTone(label, tone);
  label->setText(text);
  label->setVisible(!text.isEmpty() || label->objectName() == "projectFormStatus");  // the status holds the buttons in place
}

inline void OfferValues(QLineEdit* field, const QStringList& values) {
  auto* completer = new QCompleter(values, field);
  completer->setCaseSensitivity(Qt::CaseInsensitive);
  completer->setFilterMode(Qt::MatchContains);
  field->setCompleter(completer);
}

/// A line of plain text that wraps. \p tone may be null.
QLabel* Text(const QString& text, const char* objectName, const char* tone, QWidget* parent);
/// A button that reads as a link.
QPushButton* Link(const QString& text, const QString& spoken, QWidget* parent);

/// The frame of a form: a page that scrolls, and a footer with the status line and the two buttons.
struct Shell {
  QStackedWidget* pages = nullptr;
  QScrollArea* scroll = nullptr;
  QWidget* body = nullptr;
  QVBoxLayout* page = nullptr;
  QLabel* status = nullptr;
  QPushButton *cancel = nullptr, *action = nullptr;
};
Shell BuildShell(QDialog* dialog);
/// Call once the fields are made, so Tab reaches the buttons last. \p name begins the buttons' object names;
/// \p action is what the main button says.
void AddFooter(QDialog* dialog, Shell* shell, const QString& name, const QString& action);
/// As big as \p want, or as the window it opens over allows.
void SizeToWindow(QDialog* dialog, QSize want);
/// The same, just tall enough to show the whole page at \p width.
void SizeToPage(QDialog* dialog, const Shell& shell, int width);

/// Turns the form into its last page: what was made, with \p lines of detail, and a main button that shows it
/// in its folder. Returns the layout of the card.
QVBoxLayout* ShowDone(QDialog* dialog, const Shell& shell, const QString& title, const QString& summary,
                      const QString& path, const QStringList& lines, std::function<void()> showInFolder);

}  // namespace projectform

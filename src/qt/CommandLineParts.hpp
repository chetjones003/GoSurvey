#pragma once
// Pieces shared by the command line, its log and the prompt at the cursor, so the three read as one tool.
#include "QtTheme.hpp"
#include <QEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextDocumentFragment>
#include <algorithm>
#include <functional>
#include <vector>

/// One keyword option of a step prompt. `html` highlights the letters to type; `shortcut` is what they submit.
struct PromptChip {
  QString html;
  QString shortcut;
};

/// Lays its items out left to right and starts a new row when one does not fit.
class WrapLayout final : public QLayout {
 public:
  explicit WrapLayout(QWidget* parent, int preferredWidth = 380) : QLayout(parent), m_PreferredWidth(preferredWidth) {
    setContentsMargins(0, 0, 0, 0);
    setSpacing(5);
  }
  ~WrapLayout() override {
    while (QLayoutItem* item = takeAt(0)) delete item;
  }

  void SetPreferredWidth(int width) {
    if (m_PreferredWidth == width) return;
    m_PreferredWidth = width;
    invalidate();
  }
  /// Removes every item. The widgets go on the next event-loop turn: one of them may be handling a click.
  void Clear() {
    while (QLayoutItem* item = takeAt(0)) {
      item->widget()->hide();
      item->widget()->deleteLater();
      delete item;
    }
    invalidate();
  }

  void addItem(QLayoutItem* item) override { m_Items.push_back(item); }
  int count() const override { return static_cast<int>(m_Items.size()); }
  QLayoutItem* itemAt(int index) const override {
    return index >= 0 && index < count() ? m_Items[static_cast<size_t>(index)] : nullptr;
  }
  QLayoutItem* takeAt(int index) override {
    QLayoutItem* item = itemAt(index);
    if (item) m_Items.erase(m_Items.begin() + index);
    return item;
  }
  Qt::Orientations expandingDirections() const override { return {}; }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return Arrange(QRect(0, 0, width, 0), false); }
  QSize minimumSize() const override { return {40, 0}; }
  QSize sizeHint() const override {
    int natural = 0;
    for (const QLayoutItem* item : m_Items)
      if (!item->isEmpty()) natural += item->sizeHint().width() + (natural ? spacing() : 0);
    const QMargins margins = contentsMargins();
    const int width = std::min(natural + margins.left() + margins.right(), m_PreferredWidth);
    return {width, heightForWidth(width)};
  }
  void setGeometry(const QRect& rect) override {
    QLayout::setGeometry(rect);
    Arrange(rect, true);
  }

 private:
  int Arrange(const QRect& outer, bool apply) const {
    struct Placed {
      QLayoutItem* item;
      QRect box;
    };
    const QMargins margins = contentsMargins();
    const int left = outer.x() + margins.left();
    const int room = std::max(1, outer.width() - margins.left() - margins.right());
    std::vector<Placed> row;
    int x = left, y = outer.y() + margins.top(), rowHeight = 0;
    const auto finishRow = [&] {
      if (apply)
        for (const Placed& placed : row)
          placed.item->setGeometry(placed.box.translated(0, (rowHeight - placed.box.height()) / 2));
      row.clear();
    };
    for (QLayoutItem* item : m_Items) {
      if (item->isEmpty()) continue;
      const int width = std::min(item->sizeHint().width(), room);
      const int height = item->hasHeightForWidth() ? item->heightForWidth(width) : item->sizeHint().height();
      if (!row.empty() && x + width > left + room) {
        finishRow();
        x = left;
        y += rowHeight + spacing();
        rowHeight = 0;
      }
      row.push_back({item, QRect(x, y, width, height)});
      rowHeight = std::max(rowHeight, height);
      x += width + spacing();
    }
    finishRow();
    return y + rowHeight + margins.bottom() - outer.y();
  }

  std::vector<QLayoutItem*> m_Items;
  int m_PreferredWidth;
};

/// Rich text that wants one line and wraps only when it is given less. A plain wrapping QLabel asks for a narrow block.
class PromptText final : public QLabel {
 public:
  using QLabel::QLabel;
  QSize sizeHint() const override {
    ensurePolished();
    QFont bold = font();
    bold.setBold(true);
    const QFontMetrics metrics(bold);
    return {metrics.horizontalAdvance(QTextDocumentFragment::fromHtml(text()).toPlainText()) + 6, metrics.height() + 2};
  }
};

/// A prompt option. With `chosen` set it is a button: a click, Enter or Space picks it.
class PromptChipLabel final : public QLabel {
 public:
  PromptChipLabel(const PromptChip& chip, QWidget* parent, std::function<void()> chosen = {})
      : QLabel(chip.html, parent), m_Chosen(std::move(chosen)) {
    setObjectName("promptChip");
    setTextFormat(Qt::RichText);
    if (!m_Chosen) return;
    setProperty("clickable", true);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAccessibleName(QTextDocumentFragment::fromHtml(chip.html).toPlainText());
  }

 protected:
  // Both press and release stay here, so the drawing under the command line never sees a pick.
  void mousePressEvent(QMouseEvent* event) override { event->accept(); }
  void mouseReleaseEvent(QMouseEvent* event) override {
    event->accept();
    if (m_Chosen && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) Choose();
  }
  void keyPressEvent(QKeyEvent* event) override {
    const int key = event->key();
    if (m_Chosen && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)) Choose();
    else QLabel::keyPressEvent(event);
  }

 private:
  void Choose() {
    const auto chosen = m_Chosen;  // choosing rebuilds the prompt, this chip included
    chosen();
  }
  std::function<void()> m_Chosen;
};

/// What a line of the command log is: something the user entered, a report from a named command, or a problem.
struct LogLineParts {
  int entered = 0;  ///< length of "Command: " when the line echoes what was typed
  int source = 0;   ///< length of the command or task name before its dash
  bool problem = false;
};

inline LogLineParts ReadLogLine(const QString& line) {
  LogLineParts parts;
  static const QString echo = QStringLiteral("Command: ");
  if (line.startsWith(echo)) {
    parts.entered = static_cast<int>(echo.size());
    return parts;
  }
  static const QRegularExpression source(QStringLiteral("^([A-Z][\\w./ ]{1,38}?) (?:\\x{2014}|-) "));
  if (const auto match = source.match(line); match.hasMatch()) parts.source = static_cast<int>(match.capturedLength(1));
  static const QRegularExpression problem(
      QStringLiteral("\\b(unknown command|could not|cannot|can't|failed|invalid|not found|error:)"),
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression none(QStringLiteral("\\b(no|0) (\\w+ )?(errors?|failed|invalid)"),
                                       QRegularExpression::CaseInsensitiveOption);
  parts.problem = problem.match(line).hasMatch() && !none.match(line).hasMatch();
  return parts;
}

/// The colours of the log, for the full log and for the recent lines above the command line.
struct LogColors {
  QColor text, muted, source, entered, problem;
  static LogColors Current() {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    return {QColor(QtNeutral(dark, 15, 14)), QColor(QtNeutral(dark, 11, 9)), QColor(QtNeutral(dark, 19)),
            QColor(QtAccentFor(dark).strong), QColor(QtErrorText(dark))};
  }
};

inline QString LogLineHtml(const QString& line, const LogColors& colors) {
  const LogLineParts parts = ReadLogLine(line);
  const auto span = [](const QString& text, const QColor& color, bool strong) {
    return QString("<span style=\"color:%1;%2\">%3</span>")
        .arg(color.name(), strong ? QString(" font-weight:600;") : QString(), text.toHtmlEscaped());
  };
  if (parts.entered)
    return span(QString(QChar(0x203a)) + " ", colors.muted, true) + span(line.mid(parts.entered), colors.entered, true);
  return span(line.left(parts.source), colors.source, true) +
         span(line.mid(parts.source), parts.problem ? colors.problem : colors.text, false);
}

/// Colours the full log without touching its text, so what is copied is exactly what was logged.
class LogHighlighter final : public QSyntaxHighlighter {
 public:
  explicit LogHighlighter(QTextDocument* document) : QSyntaxHighlighter(document), m_Colors(LogColors::Current()) {}
  void RefreshTheme() {
    m_Colors = LogColors::Current();
    rehighlight();
  }

 protected:
  void highlightBlock(const QString& line) override {
    const LogLineParts parts = ReadLogLine(line);
    const int length = static_cast<int>(line.size());
    if (parts.entered) {
      setFormat(0, parts.entered, m_Colors.muted);
      setFormat(parts.entered, length - parts.entered, Strong(m_Colors.entered));
      return;
    }
    setFormat(0, length, parts.problem ? m_Colors.problem : m_Colors.text);
    if (parts.source) setFormat(0, parts.source, Strong(m_Colors.source));
  }

 private:
  static QTextCharFormat Strong(const QColor& color) {
    QTextCharFormat format;
    format.setForeground(color);
    format.setFontWeight(QFont::DemiBold);
    return format;
  }
  LogColors m_Colors;
};

/// A soft shadow that follows a card floating over the drawing. It never takes the mouse.
class CardShadow final : public QWidget {
 public:
  explicit CardShadow(QWidget* card) : QWidget(card->parentWidget()), m_Card(card) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    card->installEventFilter(this);
    Follow();
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    const auto type = event->type();
    if (watched == m_Card && (type == QEvent::Move || type == QEvent::Resize || type == QEvent::Show || type == QEvent::Hide))
      Follow();
    return QWidget::eventFilter(watched, event);
  }
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 13));
    const QRectF card = QRectF(rect()).adjusted(kReach, kReach, -kReach, -kReach);
    for (int step = 1; step <= kReach; ++step)
      painter.drawRoundedRect(card.adjusted(-step, -step, step, step), 6 + step, 6 + step);
  }

 private:
  void Follow() {
    setVisible(!m_Card->isHidden());
    if (isHidden()) return;
    setGeometry(m_Card->geometry().adjusted(-kReach, -kReach + 2, kReach, kReach + 2));
    stackUnder(m_Card);
  }
  static constexpr int kReach = 8;
  QWidget* m_Card;
};

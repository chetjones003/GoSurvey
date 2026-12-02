// The in-place text editor's controls (issue #1624): the contextual Text Editor ribbon tab, the floating Text
// Formatting toolbar and the ruler, as in AutoCAD. Both bars run the same tools, by name, through
// RunTextEditorTool, and show the same state through SyncTextEditorRibbon.

#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtAccent.hpp"
#include "QtText.hpp"
#include "TextEditOps.hpp"
#include "TextEditorIcons.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QFrame>
#include <QFontComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QSignalBlocker>
#include <QTextDocumentFragment>
#include <QTextList>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

struct Symbol {
  const char* name;
  const char* text;
};
// AutoCAD's Symbol menu, in its order.
constexpr Symbol kSymbols[] = {
    {"Degree", "\xC2\xB0"},           {"Plus/Minus", "\xC2\xB1"},        {"Diameter", "\xC3\x98"},
    {"Almost Equal", "\xE2\x89\x88"}, {"Angle", "\xE2\x88\xA0"},         {"Boundary Line", "\xEE\x84\x80"},
    {"Center Line", "\xE2\x84\x84"},  {"Delta", "\xCE\x94"},             {"Electrical Phase", "\xCF\x86"},
    {"Flow Line", "\xEE\x84\x81"},    {"Identity", "\xE2\x89\xA1"},      {"Initial Length", "\xEE\x88\x80"},
    {"Monument Line", "\xEE\x84\x82"}, {"Not Equal", "\xE2\x89\xA0"},    {"Ohm", "\xE2\x84\xA6"},
    {"Omega", "\xCE\xA9"},            {"Property Line", "\xE2\x85\x8A"}, {"Subscript 2", "\xE2\x82\x82"},
    {"Squared", "\xC2\xB2"},          {"Cubed", "\xC2\xB3"},             {"Non-breaking Space", "\xC2\xA0"},
};

struct Tool {
  const char* id;
  const char* text;
  const char* tip;
  bool checkable;
};
// Every button either bar shows, by the name RunTextEditorTool knows it by.
constexpr Tool kTools[] = {
    {"bold", "B", "Bold (Ctrl+B)", true},
    {"italic", "I", "Italic (Ctrl+I)", true},
    {"strike", "S", "Strikethrough", true},
    {"underline", "U", "Underline (Ctrl+U)", true},
    {"overline", "O", "Overline", true},
    {"caps", "ABC", "All caps: shown in capitals, the typed casing kept", true},
    {"sup", "x\xC2\xB2", "Superscript", true},
    {"sub", "x\xE2\x82\x82", "Subscript", true},
    {"stack", "a/b", "Stack the selected 1/2, 1#2 or 1^2 as a fraction", true},
    {"undo", "Undo", "Undo (Ctrl+Z)", false},
    {"redo", "Redo", "Redo (Ctrl+Y)", false},
    {"alignDefault", "Def", "Default: the object's justification", true},
    {"alignLeft", "L", "Left", true},
    {"alignCenter", "C", "Center", true},
    {"alignRight", "R", "Right", true},
    {"alignJustify", "J", "Justify", true},
    {"alignDistribute", "D", "Distribute", true},
    {"ruler", "Ruler", "Show the ruler over the text", true},
    {"find", "Find and\nReplace", "Find and replace text in this object (Ctrl+R)", false},
    {"close", "Close\nText Editor", "Keep the edit and close the editor (Ctrl+Enter)", false},
};

const Tool* FindTool(const char* id) {
  for (const Tool& tool : kTools)
    if (std::string(tool.id) == id) return &tool;
  return nullptr;
}

/// The ruler over the editor: a tick every text height, and a handle at its right end that drags the width.
class TextRuler final : public QWidget {
public:
  explicit TextRuler(QWidget* parent) : QWidget(parent) {
    setObjectName("textEdRuler");
    setFixedHeight(18);
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
  }
  double tickPx = 10;
  std::function<void(int)> dragged;  ///< the new width in pixels

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor bg = dark ? QColor(36, 41, 46, 240) : QColor(238, 240, 242, 240);
    const QColor border = dark ? QColor("#4d565e") : QColor("#b8c0c8");
    painter.fillRect(rect(), bg);
    painter.setPen(border);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    painter.setPen(dark ? QColor("#8d99a3") : QColor("#5c6670"));
    const double step = std::max(4.0, tickPx);
    for (int i = 0; i * step < width() - 18; ++i) {
      const double x = 4 + i * step;
      const int h = i % 5 == 0 ? 8 : 4;
      painter.drawLine(QPointF(x, height() - 2), QPointF(x, height() - 2 - h));
    }
    // Width drag handle tab on the right edge.
    const QRect tab(width() - 16, 1, 15, height() - 2);
    painter.fillRect(tab, dark ? QColor(52, 59, 66) : QColor(220, 224, 228));
    painter.setPen(QPen(QColor(QtAccentFor(dark).strong), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const int cx = tab.center().x(), cy = tab.center().y();
    painter.drawPolyline(QPolygon{{cx - 2, cy - 3}, {cx - 5, cy}, {cx - 2, cy + 3}});
    painter.drawPolyline(QPolygon{{cx + 2, cy - 3}, {cx + 5, cy}, {cx + 2, cy + 3}});
  }
  void enterEvent(QEnterEvent* event) override {
    if (parentWidget()) parentWidget()->update();
    QWidget::enterEvent(event);
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    setCursor(m_Dragging || event->position().x() > width() - 18 ? Qt::SizeHorCursor : Qt::ArrowCursor);
    if (m_Dragging && dragged) dragged(std::max(30, qRound(event->position().x()) + 8));
    event->accept();
  }
  void mousePressEvent(QMouseEvent* event) override {
    m_Dragging = event->button() == Qt::LeftButton && event->position().x() > width() - 18;
    event->accept();
  }
  void mouseReleaseEvent(QMouseEvent* event) override {
    m_Dragging = false;
    event->accept();
  }

private:
  bool m_Dragging = false;
};

/// Floating toolbar container: absorbs mouse clicks on padding/gaps so they never dismiss the editor behind it.
class FloatingToolbarFrame final : public QFrame {
public:
  explicit FloatingToolbarFrame(QWidget* parent) : QFrame(parent) {}

protected:
  void enterEvent(QEnterEvent* event) override {
    if (parentWidget()) parentWidget()->update();
    QFrame::enterEvent(event);
  }
  void mousePressEvent(QMouseEvent* event) override { event->accept(); }
  void mouseReleaseEvent(QMouseEvent* event) override { event->accept(); }
};

/// The floating toolbar's title bar: dragging it moves the toolbar.
class ToolbarTitle final : public QWidget {
public:
  explicit ToolbarTitle(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground, true);
    setCursor(Qt::SizeAllCursor);
  }
  std::function<void(QPoint)> moved;  ///< by this much

protected:
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) m_Last = event->globalPosition().toPoint();
    event->accept();
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (!(event->buttons() & Qt::LeftButton) || !moved) return;
    const QPoint at = event->globalPosition().toPoint();
    moved(at - m_Last);
    m_Last = at;
    event->accept();
  }
  void mouseReleaseEvent(QMouseEvent* event) override { event->accept(); }

private:
  QPoint m_Last;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The tools

void EditorWindow::RunTextEditorTool(const QString& id, bool on) {
  QTextEdit* edit = m_InPlaceText.data();
  if (!edit) return;
  const auto format = [&](const std::function<void(QTextCharFormat&)>& change) { ChangeFormat(edit, change); };
  if (id == "bold") format([&](QTextCharFormat& f) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
  else if (id == "italic") format([&](QTextCharFormat& f) { f.setFontItalic(on); });
  else if (id == "underline") format([&](QTextCharFormat& f) { f.setFontUnderline(on); });
  else if (id == "overline") format([&](QTextCharFormat& f) { f.setFontOverline(on); });
  else if (id == "strike") format([&](QTextCharFormat& f) { f.setFontStrikeOut(on); });
  else if (id == "caps") format([&](QTextCharFormat& f) { f.setFontCapitalization(on ? QFont::AllUppercase : QFont::MixedCase); });
  else if (id == "sup" || id == "sub") {
    const auto align = id == "sup" ? QTextCharFormat::AlignSuperScript : QTextCharFormat::AlignSubScript;
    format([&](QTextCharFormat& f) { f.setVerticalAlignment(on ? align : QTextCharFormat::AlignNormal); });
  } else if (id == "stack") {
    const QString selected = edit->textCursor().selectedText();
    if (on && !selected.contains('/') && !selected.contains('#') && !selected.contains('^')) {
      m_Log.push_back("Stack — select text with a /, # or ^ between its top and bottom, such as 1/2.");
      SyncTextEditorRibbon();
      return;
    }
    format([&](QTextCharFormat& f) { QtSetRunStack(f, on); });
  } else if (id == "upper") ChangeText(edit, [](const QString& s) { return s.toUpper(); });
  else if (id == "lower") ChangeText(edit, [](const QString& s) { return s.toLower(); });
  else if (id.startsWith("align")) {
    const char code = id == "alignLeft" ? 'l' : id == "alignCenter" ? 'c' : id == "alignRight" ? 'r'
                      : id == "alignJustify" ? 'j' : id == "alignDistribute" ? 'd' : 0;
    QTextCursor cursor = edit->textCursor();
    QtSetBlockStyle(cursor, code, "-");
  } else if (id.startsWith("list")) {
    const std::string list = id == "listBullet" ? "bullet" : id == "listNumber" ? "number"
                             : id == "listLower" ? "lower" : id == "listUpper" ? "upper" : "";
    QTextCursor cursor = edit->textCursor();
    QtSetBlockStyle(cursor, '-', list);
  } else if (id == "removeCharacter" || id == "removeAll") {
    QTextCursor cursor = edit->textCursor();
    if (!cursor.hasSelection()) cursor.select(QTextCursor::Document);
    cursor.setCharFormat(QTextCharFormat());
    if (id == "removeAll") QtSetBlockStyle(cursor, 0, "");
  } else if (id == "removeParagraph") {
    QTextCursor cursor = edit->textCursor();
    QtSetBlockStyle(cursor, 0, "");
  } else if (id == "combineParagraphs") {
    QTextCursor cursor = edit->textCursor();
    if (cursor.hasSelection()) {
      QString text = cursor.selection().toPlainText();
      text.replace('\n', ' ');
      cursor.insertText(text);
    }
  } else if (id == "undo") edit->undo();
  else if (id == "redo") edit->redo();
  else if (id == "find") ShowTextFindReplace();
  else if (id == "close") { CloseInPlaceTextEditor(true); return; }
  else if (id == "toolbar") {
    QSettings().setValue("editor/textToolbar", on);
    if (m_TextToolbar) {
      m_TextToolbar->setVisible(on);
      if (on) m_TextToolbar->raise();
    }
    PlaceInPlaceTextEditor();
  } else if (id == "ruler") {
    QSettings().setValue("editor/textRuler", on);
    if (m_TextRuler) {
      m_TextRuler->setVisible(on);
      if (on) m_TextRuler->raise();
    }
    PlaceInPlaceTextEditor();
  }
  if (m_InPlaceText) m_InPlaceText->setFocus();
  SyncTextEditorRibbon();
}

void EditorWindow::SetTextEditorFactor(int which, double value) {
  QTextEdit* edit = m_InPlaceText.data();
  if (!edit || !(value == value)) return;
  const int basePx = edit->document()->defaultFont().pixelSize();
  ChangeFormat(edit, [&](QTextCharFormat& f) { QtSetRunFactor(f, which, value, basePx); });
  edit->setFocus();
  SyncTextEditorRibbon();
}

/// A button for tool \p id, in \p parent: an icon, icon beside text (\p showText), or for \p large an icon over text.
QToolButton* EditorWindow::TextEditorButton(QWidget* parent, const char* id, bool large, int rowHeight, bool showText) {
  const Tool* tool = FindTool(id);
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const QColor ink = palette().color(QPalette::WindowText), accent(QtAccentFor(dark).strong);
  auto* button = new QToolButton(parent);
  button->setObjectName(QString("textEd_") + id);
  if (tool) {
    button->setText(QString::fromUtf8(tool->text));
    button->setToolTip(tool->tip);
    button->setCheckable(tool->checkable);
  }
  const int iconPx = large ? 22 : (rowHeight >= 22 ? 16 : 14);
  button->setIcon(TextEditorIcon(id, ink, accent, iconPx));
  button->setIconSize(QSize(iconPx, iconPx));
  button->setToolButtonStyle(large ? Qt::ToolButtonTextUnderIcon
                                   : showText ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
  button->setAutoRaise(true);
  button->setFocusPolicy(Qt::NoFocus);
  if (large) {
    button->setMinimumWidth(48);
    button->setFixedHeight(56);
  } else if (showText) {
    button->setFixedHeight(rowHeight);
  } else {
    button->setFixedSize(rowHeight + 2, rowHeight);
  }
  const QString name(id);
  if (tool) connect(button, &QToolButton::clicked, this, [this, name](bool on) { RunTextEditorTool(name, on); });
  return button;
}

/// A drop-down button whose menu runs tools: \p icon beside \p text, or over it when \p large.
QToolButton* EditorWindow::TextEditorMenuButton(QWidget* parent, const char* objectName, const char* icon,
                                                const QString& text, const QString& tip,
                                                const std::vector<std::pair<QString, QString>>& items, bool large,
                                                int rowHeight) {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  auto* button = new QToolButton(parent);
  button->setObjectName(objectName);
  button->setText(text);
  button->setToolTip(tip);
  const int iconPx = large ? 22 : (rowHeight >= 22 ? 16 : 14);
  button->setIcon(TextEditorIcon(icon, palette().color(QPalette::WindowText), QColor(QtAccentFor(dark).strong), iconPx));
  button->setIconSize(QSize(iconPx, iconPx));
  button->setToolButtonStyle(large ? Qt::ToolButtonTextUnderIcon : text.isEmpty() ? Qt::ToolButtonIconOnly
                                                                                   : Qt::ToolButtonTextBesideIcon);
  button->setAutoRaise(true);
  button->setFocusPolicy(Qt::NoFocus);
  if (large) {
    button->setMinimumWidth(52);
    button->setFixedHeight(56);
  } else {
    button->setFixedHeight(rowHeight);
    if (text.isEmpty()) button->setFixedWidth(rowHeight + 10);
  }
  auto* menu = new QMenu(button);
  for (const auto& [label, id] : items) {
    if (label.isEmpty()) { menu->addSeparator(); continue; }
    QAction* action = menu->addAction(label);
    action->setData(id);
    if (id == "toolbar") {
      action->setCheckable(true);
      connect(action, &QAction::triggered, this, [this, id](bool checked) { RunTextEditorTool(id, checked); });
    } else {
      connect(action, &QAction::triggered, this, [this, id] { RunTextEditorTool(id, true); });
    }
  }
  button->setMenu(menu);
  button->setPopupMode(QToolButton::InstantPopup);
  return button;
}

/// The Symbol menu, on \p button.
void EditorWindow::FillTextSymbolMenu(QToolButton* button) {
  for (const Symbol& symbol : kSymbols) {
    const QString text = QString::fromUtf8(symbol.text);
    connect(button->menu()->addAction(QString("%1\t%2").arg(symbol.name, text)), &QAction::triggered, this, [this, text] {
      if (!m_InPlaceText) return;
      m_InPlaceText->textCursor().insertText(text);
      m_InPlaceText->setFocus();
    });
  }
}

/// The Justification menu: where the text hangs from its insertion point.
QToolButton* EditorWindow::TextJustifyButton(QWidget* parent, bool large, int rowHeight) {
  auto* justify = TextEditorMenuButton(parent, "textEdJustify", "justify", large ? "Justification" : QString(),
                                       "Justification: where the text hangs from its insertion point", {}, large, rowHeight);
  const char* names[] = {"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center", "Middle Right",
                         "Bottom Left", "Bottom Center", "Bottom Right"};
  for (int i = 0; i < 9; ++i) {
    auto* action = justify->menu()->addAction(names[i]);
    action->setCheckable(true);
    action->setData(i + 1);
    connect(action, &QAction::triggered, this, [this, i] {
      m_TextEdit.attach = i + 1;
      PlaceInPlaceTextEditor();
      SyncTextEditorRibbon();
      if (m_InPlaceText) m_InPlaceText->setFocus();
    });
  }
  return justify;
}

QComboBox* EditorWindow::TextEditorStyleBox(QWidget* parent, int width, int rowHeight) {
  auto* style = new QComboBox(parent);
  style->setObjectName("textEdStyle");
  style->setToolTip("Text style");
  style->setFixedSize(width, rowHeight);
  style->setFocusPolicy(Qt::NoFocus);
  connect(style, &QComboBox::activated, this, [this, style](int) {
    m_TextEdit.styleName = style->currentText().toStdString();
    if (const auto* found = TextStyles::Find(m_State.drawing.textStyles, m_TextEdit.styleName); found && m_InPlaceText) {
      QTextCharFormat format;
      format.setFontFamilies({QtFontFamilyForCadFont(found->fontFamily)});
      QTextCursor all(m_InPlaceText->document());
      all.select(QTextCursor::Document);
      all.mergeCharFormat(format);
    }
    PlaceInPlaceTextEditor();
    SyncTextEditorRibbon();
    if (m_InPlaceText) m_InPlaceText->setFocus();
  });
  return style;
}

QWidget* EditorWindow::TextEditorFactorBox(QWidget* parent, int which, int rowHeight) {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const QColor ink = palette().color(QPalette::WindowText), accent(QtAccentFor(dark).strong);
  auto* holder = new QWidget(parent);
  auto* row = new QHBoxLayout(holder);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(3);
  const char* iconId = which == 'q' ? "oblique" : which == 't' ? "tracking" : "width";
  const char* tip = which == 'q' ? "Oblique angle (degrees)"
                                 : which == 't' ? "Tracking: spacing between characters" : "Width factor";
  const int iconPx = rowHeight >= 22 ? 16 : 14;
  auto* glyph = new QLabel(holder);
  glyph->setPixmap(TextEditorIcon(iconId, ink, accent, iconPx).pixmap(iconPx, iconPx));
  glyph->setToolTip(tip);
  glyph->setFixedSize(iconPx, rowHeight);
  glyph->setAlignment(Qt::AlignCenter);
  row->addWidget(glyph);
  auto* box = new QDoubleSpinBox(holder);
  box->setObjectName(QString("textEdFactor_") + QChar(which));
  box->setDecimals(4);
  box->setFocusPolicy(Qt::ClickFocus);
  box->setFixedSize(74, rowHeight);
  box->setToolTip(tip);
  if (which == 'q') {
    box->setRange(-85, 85);
    box->setSingleStep(5);
  } else {
    box->setRange(which == 't' ? 0.75 : 0.1, which == 't' ? 4.0 : 10.0);
    box->setSingleStep(0.1);
  }
  connect(box, &QDoubleSpinBox::editingFinished, this, [this, box, which] { SetTextEditorFactor(which, box->value()); });
  connect(box, &QDoubleSpinBox::valueChanged, this, [this, box, which](double value) {
    if (box->hasFocus() || box->underMouse()) SetTextEditorFactor(which, value);
  });
  row->addWidget(box);
  holder->setFixedHeight(rowHeight);
  return holder;
}

QComboBox* EditorWindow::TextEditorHeightBox(QWidget* parent, int width, int rowHeight) {
  auto* height = new QComboBox(parent);
  height->setObjectName("textEdHeight");
  height->setEditable(true);
  height->setToolTip("Text height: of the selected text, or of the whole object when nothing is selected");
  height->setFixedSize(width, rowHeight);
  connect(height->lineEdit(), &QLineEdit::editingFinished, this, [this, height] {
    bool ok = false;
    const double value = height->currentText().toDouble(&ok);
    if (!ok || !(value > 0) || !std::isfinite(value) || !m_InPlaceText) return;
    InPlaceFrame frame;
    if (!InPlaceTextFrame(&frame)) return;
    if (m_InPlaceText->textCursor().hasSelection()) {
      SetTextEditorFactor('h', value / frame.heightWorld);  // a run as tall as typed
      return;
    }
    m_TextEdit.heightWorld = value;
    PlaceInPlaceTextEditor();
    m_InPlaceText->setFocus();
  });
  connect(height, &QComboBox::activated, height->lineEdit(), &QLineEdit::editingFinished);
  return height;
}

QFontComboBox* EditorWindow::TextEditorFontBox(QWidget* parent, int width, int rowHeight) {
  auto* family = new QFontComboBox(parent);
  family->setObjectName("textEdFont");
  family->setToolTip("Font of the selected text");
  family->setFixedSize(width, rowHeight);
  family->setFocusPolicy(Qt::NoFocus);
  connect(family, &QFontComboBox::activated, this, [this, family](int) {
    if (!m_InPlaceText) return;
    ChangeFormat(m_InPlaceText, [&](QTextCharFormat& f) { f.setFontFamilies({family->currentFont().family()}); });
    m_InPlaceText->setFocus();
  });
  return family;
}

QToolButton* EditorWindow::TextEditorColorButton(QWidget* parent, int rowHeight) {
  auto* color = new QToolButton(parent);
  color->setObjectName("textEdColor");
  color->setText("ByLayer");
  color->setToolTip("Color of the selected text");
  color->setAutoRaise(true);
  color->setFocusPolicy(Qt::NoFocus);
  color->setFixedHeight(rowHeight);
  color->setMinimumWidth(78);
  color->setIconSize(QSize(12, 12));
  color->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  connect(color, &QToolButton::clicked, this, [this] {
    QTextEdit* e = m_InPlaceText.data();
    if (!e) return;
    const QBrush brush = e->currentCharFormat().foreground();
    std::string storage = brush.style() == Qt::NoBrush ? std::string("ByLayer")
                                                       : "#" + brush.color().name().mid(1).toUpper().toStdString();
    if (PickCadColor(this, "Text color", &storage, true)) {
      QColor chosen;
      const bool inherit = !CadColorOf(storage, &chosen);
      ChangeFormat(e, [&](QTextCharFormat& f) {
        if (inherit) f.clearForeground();
        else f.setForeground(chosen);
      });
    }
    if (m_InPlaceText) m_InPlaceText->setFocus();
    SyncTextEditorRibbon();
  });
  return color;
}

// ---------------------------------------------------------------------------------------------------------------
// The ribbon tab

void EditorWindow::FillTextEditorPanel(const QString& panelName, QWidget* panel, QGridLayout* grid) {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  panel->setStyleSheet(QtApplyAccent(
      "QComboBox, QAbstractSpinBox { padding:0px 4px; min-height:0px; }"
      "QToolButton { padding:1px 3px; border:1px solid transparent; border-radius:3px; }"
      "QToolButton:hover { border-color:@edge@; }"
      "QToolButton:checked { background:@tint@; border-color:@edge@; }"
      "QToolButton::menu-indicator { subcontrol-position:right center; width:8px; }", dark));
  grid->setHorizontalSpacing(4);
  grid->setVerticalSpacing(0);
  for (int r = 0; r < 3; ++r) grid->setRowMinimumHeight(r, 18);
  const auto add = [&](QWidget* widget, int row, int col, int rowSpan = 1, int colSpan = 1) {
    grid->addWidget(widget, row, col, rowSpan, colSpan);
  };
  // A row of small icon buttons, packed together in one grid cell.
  const auto strip = [&](std::initializer_list<const char*> ids) {
    auto* row = new QWidget(panel);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(1);
    for (const char* id : ids) layout->addWidget(TextEditorButton(row, id, false, 18));
    layout->addStretch(1);
    return row;
  };
  if (panelName == "Style") {
    add(TextEditorStyleBox(panel, 128, 18), 0, 0);
    auto* annotative = new QToolButton(panel);
    annotative->setObjectName("textEdAnnotative");
    annotative->setText("Annotative");
    annotative->setToolTip("Annotative: the text keeps its plotted size at every annotation scale");
    annotative->setCheckable(true);
    annotative->setAutoRaise(true);
    annotative->setFocusPolicy(Qt::NoFocus);
    annotative->setFixedHeight(18);
    annotative->setIconSize(QSize(14, 14));
    annotative->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    annotative->setIcon(TextEditorIcon("annotative", palette().color(QPalette::WindowText), QColor(QtAccentFor(dark).strong), 14));
    add(annotative, 1, 0);
    connect(annotative, &QToolButton::toggled, this, [this](bool on) {
      m_TextEdit.annotativeSet = true;
      m_TextEdit.annotative = on;
      if (m_InPlaceText) m_InPlaceText->setFocus();
    });
    auto* heightRow = new QWidget(panel);
    auto* hl = new QHBoxLayout(heightRow);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(4);
    auto* hLabel = new QLabel("Height", heightRow);
    hLabel->setFixedHeight(18);
    hl->addWidget(hLabel);
    hl->addWidget(TextEditorHeightBox(heightRow, 82, 18));
    add(heightRow, 2, 0);
    return;
  }
  if (panelName == "Formatting") {
    add(strip({"bold", "italic", "strike", "underline", "overline"}), 0, 0);
    auto* row = strip({"sup", "sub", "stack", "caps"});
    static_cast<QHBoxLayout*>(row->layout())->insertWidget(4, TextEditorMenuButton(row, "textEdCase", "case", QString(),
        "Change the case of the selection", {{"UPPERCASE", "upper"}, {"lowercase", "lower"}}, false, 18));
    add(row, 1, 0);
    add(TextEditorColorButton(panel, 18), 2, 0);
    add(TextEditorFontBox(panel, 186, 18), 0, 1, 1, 2);
    add(TextEditorFactorBox(panel, 'q', 18), 1, 1);
    add(TextEditorFactorBox(panel, 'w', 18), 1, 2);
    add(TextEditorFactorBox(panel, 't', 18), 2, 1);
    return;
  }
  if (panelName == "Paragraph") {
    add(TextJustifyButton(panel, true), 0, 0, 3, 1);
    add(TextEditorMenuButton(panel, "textEdBullets", "bullets", "Bullets and Numbering", "Make the paragraphs a list",
                             {{"Off", "listNone"}, {"Bulleted", "listBullet"}, {"Numbered", "listNumber"},
                              {"Lettered - lowercase", "listLower"}, {"Lettered - uppercase", "listUpper"}}, false, 18),
        0, 1);
    add(strip({"alignDefault", "alignLeft", "alignCenter", "alignRight", "alignJustify", "alignDistribute"}), 2, 1);
    return;
  }
  if (panelName == "Insert") {
    auto* symbol = TextEditorMenuButton(panel, "textEdSymbol", "symbol", "Symbol", "Insert a symbol at the caret", {}, true);
    FillTextSymbolMenu(symbol);
    add(symbol, 0, 0, 3, 1);
    return;
  }
  if (panelName == "Tools") {
    add(TextEditorButton(panel, "find", true), 0, 0, 3, 1);
    return;
  }
  if (panelName == "Options") {
    add(TextEditorMenuButton(panel, "textEdMore", "more", "More", "More text options",
                             {{"Remove Character Formatting", "removeCharacter"},
                              {"Remove Paragraph Formatting", "removeParagraph"},
                              {"Remove All Formatting", "removeAll"},
                              {QString(), QString()},
                              {"Combine Paragraphs", "combineParagraphs"},
                              {QString(), QString()},
                              {"Show Text Formatting Toolbar", "toolbar"}}, false, 18),
        0, 0);
    add(TextEditorButton(panel, "ruler", false, 18, true), 1, 0);
    auto* undoRedo = new QWidget(panel);
    auto* url = new QHBoxLayout(undoRedo);
    url->setContentsMargins(0, 0, 0, 0);
    url->setSpacing(2);
    url->addWidget(TextEditorButton(undoRedo, "undo", false, 18, true));
    url->addWidget(TextEditorButton(undoRedo, "redo", false, 18, true));
    add(undoRedo, 2, 0);
    return;
  }
  if (panelName == "Close") add(TextEditorButton(panel, "close", true), 0, 0, 3, 1);
}

// ---------------------------------------------------------------------------------------------------------------
// The floating Text Formatting toolbar and the ruler

void EditorWindow::BuildTextFormattingToolbar() {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  auto* bar = new FloatingToolbarFrame(m_Viewport);
  bar->setObjectName("textFormattingToolbar");
  bar->setCursor(Qt::ArrowCursor);  // not the drawing's crosshair
  bar->setAutoFillBackground(true);
  const QString titleBg = dark ? "#2a3138" : "#dce3ea";
  const QString barBg = dark ? "#1f2429" : "#f3f5f7";
  const QString subtleBorder = dark ? "#3b444d" : "#c4ccd4";
  const QString hoverBg = dark ? "rgba(255,255,255,0.08)" : "rgba(0,0,0,0.06)";
  bar->setStyleSheet(QtApplyAccent(QString(
      "QFrame#textFormattingToolbar { background:%1; border:1px solid %2; border-radius:5px; }"
      "QWidget#textFormattingTitle { background:%3; border-bottom:1px solid %2;"
      "  border-top-left-radius:4px; border-top-right-radius:4px; }"
      "QLabel#textFormattingTitleText { font-weight:600; font-size:11px; }"
      "QToolButton#textFormattingClose { border:none; border-radius:3px; font-size:13px; font-weight:600; padding:0; }"
      "QToolButton#textFormattingClose:hover { background:#c93c37; color:#ffffff; }"
      "QComboBox, QAbstractSpinBox { padding:1px 5px; min-height:0px; border-radius:3px; }"
      "QToolButton { padding:1px 3px; border:1px solid transparent; border-radius:3px; }"
      "QToolButton:hover { background:%4; border-color:@edge@; }"
      "QToolButton:checked { background:@tint@; border-color:@edge@; }"
      "QToolButton#textEd_ok { background:@tint@; border:1px solid @edge@; font-weight:600; padding:0 8px; }"
      "QToolButton#textEd_ok:hover { background:@edge@; color:#ffffff; }"
      "QToolButton::menu-indicator { subcontrol-position:right center; width:8px; }"
      "QFrame#textFormattingSeparator { background:%2; max-width:1px; min-width:1px; }")
      .arg(barBg, subtleBorder, titleBg, hoverBg), dark));
  auto* rows = new QVBoxLayout(bar);
  rows->setContentsMargins(0, 0, 0, 5);
  rows->setSpacing(4);

  auto* title = new ToolbarTitle(bar);
  title->setObjectName("textFormattingTitle");
  title->setFixedHeight(23);
  auto* titleRow = new QHBoxLayout(title);
  titleRow->setContentsMargins(8, 0, 4, 0);
  auto* titleText = new QLabel("Text Formatting", title);
  titleText->setObjectName("textFormattingTitleText");
  titleRow->addWidget(titleText);
  titleRow->addStretch(1);
  auto* hide = new QToolButton(title);
  hide->setObjectName("textFormattingClose");
  hide->setText(QString::fromUtf8("\xC3\x97"));
  hide->setToolTip("Close the toolbar (reopen from More on the Text Editor tab)");
  hide->setAutoRaise(true);
  hide->setFocusPolicy(Qt::NoFocus);
  hide->setCursor(Qt::ArrowCursor);
  hide->setFixedSize(20, 18);
  titleRow->addWidget(hide);
  connect(hide, &QToolButton::clicked, this, [this] { RunTextEditorTool("toolbar", false); });
  title->moved = [this](QPoint by) {
    if (!m_TextToolbar) return;
    QPoint at = m_TextToolbar->pos() + by;
    at.setX(std::clamp(at.x(), 0, std::max(0, m_Viewport->width() - m_TextToolbar->width())));
    at.setY(std::clamp(at.y(), 0, std::max(0, m_Viewport->height() - m_TextToolbar->height())));
    m_TextToolbar->move(at);
    m_TextToolbarAt = at;  // where the user put it, until the editor closes
  };
  rows->addWidget(title);

  constexpr int kBarRow = 24;
  const auto separator = [bar] {
    auto* wrap = new QWidget(bar);
    auto* wl = new QHBoxLayout(wrap);
    wl->setContentsMargins(3, 3, 3, 3);
    wl->setSpacing(0);
    auto* line = new QFrame(wrap);
    line->setObjectName("textFormattingSeparator");
    line->setFixedSize(1, 18);
    wl->addWidget(line);
    return wrap;
  };
  const auto row = [&] {
    auto* layout = new QHBoxLayout;
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(2);
    rows->addLayout(layout);
    return layout;
  };
  QHBoxLayout* top = row();
  top->addWidget(TextEditorStyleBox(bar, 102, kBarRow));
  top->addWidget(TextEditorFontBox(bar, 146, kBarRow));
  top->addWidget(TextEditorHeightBox(bar, 66, kBarRow));
  top->addWidget(separator());
  for (const char* id : {"bold", "italic", "strike", "underline", "overline"})
    top->addWidget(TextEditorButton(bar, id, false, kBarRow));
  top->addWidget(separator());
  for (const char* id : {"undo", "redo"}) top->addWidget(TextEditorButton(bar, id, false, kBarRow));
  top->addWidget(separator());
  top->addWidget(TextEditorButton(bar, "stack", false, kBarRow));
  top->addWidget(TextEditorColorButton(bar, kBarRow));
  top->addWidget(separator());
  top->addWidget(TextEditorButton(bar, "ruler", false, kBarRow));
  auto* ok = new QToolButton(bar);
  ok->setObjectName("textEd_ok");
  ok->setText("OK");
  ok->setToolTip("Keep the edit and close the editor (Ctrl+Enter)");
  ok->setFocusPolicy(Qt::NoFocus);
  ok->setFixedHeight(kBarRow);
  connect(ok, &QToolButton::clicked, this, [this] { CloseInPlaceTextEditor(true); });
  top->addWidget(ok);
  top->addStretch(1);

  QHBoxLayout* bottom = row();
  bottom->addWidget(TextJustifyButton(bar, false, kBarRow));
  bottom->addWidget(separator());
  for (const char* id : {"alignDefault", "alignLeft", "alignCenter", "alignRight", "alignJustify", "alignDistribute"})
    bottom->addWidget(TextEditorButton(bar, id, false, kBarRow));
  bottom->addWidget(TextEditorMenuButton(bar, "textEdBullets", "bullets", QString(), "Bullets and Numbering",
                                         {{"Off", "listNone"}, {"Bulleted", "listBullet"}, {"Numbered", "listNumber"},
                                          {"Lettered - lowercase", "listLower"}, {"Lettered - uppercase", "listUpper"}},
                                         false, kBarRow));
  bottom->addWidget(separator());
  bottom->addWidget(TextEditorMenuButton(bar, "textEdCase", "case", QString(), "Change the case of the selection",
                                         {{"UPPERCASE", "upper"}, {"lowercase", "lower"}}, false, kBarRow));
  for (const char* id : {"sup", "sub", "caps"}) bottom->addWidget(TextEditorButton(bar, id, false, kBarRow));
  auto* symbol = TextEditorMenuButton(bar, "textEdSymbolBar", "symbol", QString(), "Insert a symbol at the caret", {},
                                      false, kBarRow);
  FillTextSymbolMenu(symbol);
  bottom->addWidget(symbol);
  bottom->addWidget(separator());
  for (int which : {'q', 't', 'w'}) bottom->addWidget(TextEditorFactorBox(bar, which, kBarRow));
  bottom->addStretch(1);
  bar->adjustSize();
  bar->setVisible(QSettings().value("editor/textToolbar", true).toBool());
  m_TextToolbar = bar;
  m_TextToolbarAt = QPoint(-1, -1);

  auto* ruler = new TextRuler(m_Viewport);
  ruler->dragged = [this](int widthPx) {
    InPlaceFrame frame;
    if (!InPlaceTextFrame(&frame) || frame.pxPerWorld <= 0) return;
    m_TextEdit.widthWorld = widthPx / frame.pxPerWorld;
    PlaceInPlaceTextEditor();
  };
  ruler->setVisible(QSettings().value("editor/textRuler", true).toBool() && !m_State.mtextRichEditorPlain);
  m_TextRuler = ruler;
}

void EditorWindow::PlaceTextFormattingToolbar(const QRect& editor, double tickPx) {
  int top = editor.top();
  if (m_TextRuler && m_TextRuler->isVisible()) {
    auto* ruler = static_cast<TextRuler*>(m_TextRuler.data());
    ruler->tickPx = tickPx;
    const QRect rect(editor.left(), editor.top() - ruler->height(), editor.width(), ruler->height());
    if (ruler->geometry() != rect) ruler->setGeometry(rect);
    ruler->update();
    top = rect.top();
  }
  if (!m_TextToolbar) return;
  const QSize size = m_TextToolbar->sizeHint();
  if (m_TextToolbarAt.x() >= 0) {
    // Keep the user's dragged position, clamped inside the viewport if it shrinks.
    const QPoint clamped(std::clamp(m_TextToolbarAt.x(), 0, std::max(0, m_Viewport->width() - size.width())),
                         std::clamp(m_TextToolbarAt.y(), 0, std::max(0, m_Viewport->height() - size.height())));
    const QRect rect(clamped, size);
    if (m_TextToolbar->geometry() != rect) m_TextToolbar->setGeometry(rect);
    return;
  }
  int y = top - size.height() - 6;
  if (y < 4) y = editor.bottom() + 6;  // no room above: below the text
  const int x = std::clamp(editor.left(), 4, std::max(4, m_Viewport->width() - size.width() - 4));
  const QRect rect(QPoint(x, y), size);
  if (m_TextToolbar->geometry() != rect) m_TextToolbar->setGeometry(rect);
}

// ---------------------------------------------------------------------------------------------------------------
// Showing the state

void EditorWindow::SyncTextEditorRibbon() {
  QTextEdit* edit = m_InPlaceText.data();
  if (!edit) return;
  const QTextCharFormat format = edit->currentCharFormat();
  const QTextBlockFormat block = edit->textCursor().blockFormat();
  const bool aligned = block.hasProperty(QTextFormat::BlockAlignment);
  const Qt::Alignment align = block.alignment() & Qt::AlignHorizontal_Mask;
  const bool distribute = QtBlockDistributed(block);
  const auto checkAll = [this](const QString& id, bool on) {
    for (auto* button : findChildren<QToolButton*>("textEd_" + id)) {
      const QSignalBlocker block(button);
      button->setChecked(on);
    }
  };
  checkAll("bold", format.fontWeight() >= QFont::Bold);
  checkAll("italic", format.fontItalic());
  checkAll("underline", format.fontUnderline());
  checkAll("overline", format.fontOverline());
  checkAll("strike", format.fontStrikeOut());
  checkAll("caps", format.fontCapitalization() == QFont::AllUppercase);
  checkAll("sup", format.verticalAlignment() == QTextCharFormat::AlignSuperScript);
  checkAll("sub", format.verticalAlignment() == QTextCharFormat::AlignSubScript);
  checkAll("stack", QtRunStacked(format));
  checkAll("alignDefault", !aligned);
  checkAll("alignLeft", aligned && align == Qt::AlignLeft);
  checkAll("alignCenter", aligned && align == Qt::AlignHCenter);
  checkAll("alignRight", aligned && align == Qt::AlignRight);
  checkAll("alignJustify", aligned && align == Qt::AlignJustify && !distribute);
  checkAll("alignDistribute", aligned && distribute);
  checkAll("ruler", m_TextRuler && m_TextRuler->isVisible());
  if (auto* more = findChild<QToolButton*>("textEdMore"); more && more->menu())
    for (QAction* action : more->menu()->actions())
      if (action->data().toString() == "toolbar") {
        const QSignalBlocker block(action);
        action->setChecked(m_TextToolbar && m_TextToolbar->isVisible());
      }
  for (auto* button : findChildren<QToolButton*>("textEd_undo")) button->setEnabled(edit->document()->isUndoAvailable());
  for (auto* button : findChildren<QToolButton*>("textEd_redo")) button->setEnabled(edit->document()->isRedoAvailable());
  for (int which : {'q', 't', 'w'})
    for (auto* box : findChildren<QDoubleSpinBox*>(QString("textEdFactor_") + QChar(which)))
      if (!box->hasFocus()) {
        const QSignalBlocker block(box);
        box->setValue(QtRunFactor(format, which));
      }
  InPlaceFrame frame;
  const bool haveFrame = InPlaceTextFrame(&frame);
  for (auto* family : findChildren<QFontComboBox*>("textEdFont")) {
    const QSignalBlocker block(family);
    const QStringList families = format.fontFamilies().toStringList();
    family->setCurrentFont(QFont(!families.isEmpty() ? families.front()
                                                     : haveFrame ? QtFontFamilyForCadFont(frame.family) : QString()));
  }
  const bool byLayerColor = format.foreground().style() == Qt::NoBrush;
  const QColor swatchColor = byLayerColor ? (haveFrame ? frame.ink : QColor(Qt::white)) : format.foreground().color();
  const QString colorLabel = byLayerColor ? QStringLiteral("ByLayer") : swatchColor.name().toUpper();
  QPixmap swatchPixmap(12, 12);
  swatchPixmap.fill(swatchColor);
  {
    QPainter p(&swatchPixmap);
    p.setPen(palette().color(QPalette::Window).lightness() < 128 ? QColor("#6b7680") : QColor("#808a94"));
    p.drawRect(0, 0, 11, 11);
  }
  const QIcon swatchIcon(swatchPixmap);
  for (auto* swatch : findChildren<QToolButton*>("textEdColor")) {
    swatch->setIcon(swatchIcon);
    swatch->setText(colorLabel);
  }
  if (!haveFrame) return;
  for (auto* style : findChildren<QComboBox*>("textEdStyle")) {
    const QSignalBlocker block(style);
    style->clear();
    for (const TextStyle& s : m_State.drawing.textStyles) style->addItem(QString::fromStdString(s.name));
    style->setCurrentText(QString::fromStdString(m_TextEdit.styleName.empty() ? frame.styleName : m_TextEdit.styleName));
  }
  if (auto* annotative = findChild<QToolButton*>("textEdAnnotative")) {
    const QSignalBlocker block(annotative);
    annotative->setChecked(m_TextEdit.annotativeSet ? m_TextEdit.annotative : frame.annotative);
  }
  const double runHeight = frame.heightWorld * QtRunFactor(format, 'h');
  for (auto* height : findChildren<QComboBox*>("textEdHeight"))
    if (!height->lineEdit()->hasFocus()) {
      const QSignalBlocker block(height);
      if (height->count() == 0)
        for (double h : {0.08, 0.1, 0.125, 0.15, 0.2, 0.25, 0.3, 0.5, 1.0})
          height->addItem(QString::number(h * frame.unitsPerInch, 'g', 6));
      height->setEditText(QString::number(runHeight, 'g', 6));
    }
  for (auto* justify : findChildren<QToolButton*>("textEdJustify"))
    if (justify->menu())
      for (QAction* action : justify->menu()->actions()) action->setChecked(action->data().toInt() == frame.attach);
}

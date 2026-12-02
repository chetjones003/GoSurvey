// The in-place text editor (issue #1624): MTEXT and TEXT are edited where they stand in the drawing, as in
// AutoCAD, with a contextual Text Editor ribbon tab for MTEXT. Typing goes to a QTextEdit laid over the text's
// frame; Ctrl+Enter, Close Text Editor or a click elsewhere in the drawing keeps the edit, Esc drops it.

#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtAccent.hpp"
#include "QtText.hpp"


#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextFragment>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

constexpr double kMinEditorFontPx = 13.0;
void ChangeFormat(QTextEdit* edit, const std::function<void(QTextCharFormat&)>& change);  // smaller text is enlarged while it is edited, as AutoCAD does

/// The editor box. Keys that end the edit go to the window; the wheel still zooms the drawing behind it.
class InPlaceText final : public QTextEdit {
public:
  explicit InPlaceText(QWidget* parent) : QTextEdit(parent) {}
  std::function<void()> commit, cancel, findReplace;
  std::function<void(const std::function<void(QTextCharFormat&)>&)> Format;
  bool plain = false;

protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      cancel();
      return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && !plain) {
      const QTextCharFormat now = currentCharFormat();
      switch (event->key()) {
        case Qt::Key_B: Format([&](QTextCharFormat& f) { f.setFontWeight(now.fontWeight() >= QFont::Bold ? QFont::Normal : QFont::Bold); }); return;
        case Qt::Key_I: Format([&](QTextCharFormat& f) { f.setFontItalic(!now.fontItalic()); }); return;
        case Qt::Key_U: Format([&](QTextCharFormat& f) { f.setFontUnderline(!now.fontUnderline()); }); return;
        case Qt::Key_R: if (findReplace) findReplace(); return;
        default: break;
      }
    }
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (enter && (plain || (event->modifiers() & Qt::ControlModifier))) {
      commit();
      return;
    }
    QTextEdit::keyPressEvent(event);
  }
  void wheelEvent(QWheelEvent* event) override {
    QWidget* view = parentWidget();
    const QPointF at = mapTo(view, event->position().toPoint());
    QWheelEvent forwarded(at, view->mapToGlobal(at), event->pixelDelta(), event->angleDelta(), event->buttons(),
                          event->modifiers(), event->phase(), event->inverted());
    QApplication::sendEvent(view, &forwarded);
  }
};

/// Every fragment of the selection gets \p change; with no selection, the format typing continues in.
void ChangeFormat(QTextEdit* edit, const std::function<void(QTextCharFormat&)>& change) {
  QTextCursor cursor = edit->textCursor();
  if (!cursor.hasSelection()) {
    QTextCharFormat format = edit->currentCharFormat();
    change(format);
    edit->setCurrentCharFormat(format);
    return;
  }
  const int begin = cursor.selectionStart(), end = cursor.selectionEnd();
  cursor.beginEditBlock();
  for (QTextBlock block = edit->document()->findBlock(begin); block.isValid() && block.position() <= end;
       block = block.next())
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment fragment = it.fragment();
      const int a = std::max(begin, fragment.position()), b = std::min(end, fragment.position() + fragment.length());
      if (a >= b) continue;
      QTextCursor part(edit->document());
      part.setPosition(a);
      part.setPosition(b, QTextCursor::KeepAnchor);
      QTextCharFormat format = fragment.charFormat();
      change(format);
      part.setCharFormat(format);
    }
  cursor.endEditBlock();
}

/// Replaces the selected text, or the word at the caret, with \p convert of it, keeping each run's format.
void ChangeText(QTextEdit* edit, const std::function<QString(const QString&)>& convert) {
  QTextCursor cursor = edit->textCursor();
  if (!cursor.hasSelection()) cursor.select(QTextCursor::WordUnderCursor);
  const int begin = cursor.selectionStart(), end = cursor.selectionEnd();
  cursor.beginEditBlock();
  for (QTextBlock block = edit->document()->findBlock(begin); block.isValid() && block.position() <= end;
       block = block.next())
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment fragment = it.fragment();
      const int a = std::max(begin, fragment.position()), b = std::min(end, fragment.position() + fragment.length());
      if (a >= b) continue;
      QTextCursor part(edit->document());
      part.setPosition(a);
      part.setPosition(b, QTextCursor::KeepAnchor);
      part.insertText(convert(part.selectedText()), fragment.charFormat());
    }
  cursor.endEditBlock();
}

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

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The editor

bool EditorWindow::InPlaceTextFrame(InPlaceFrame* out) const {
  auto& st = const_cast<AppCommandState&>(m_State);
  CadAnnotation draft;
  const CadAnnotation* target = MtextRichEditorTargetAnnotation(st);
  if (st.mtextRichEditorPlacement) {
    const auto* session = st.sessionAs<stepengine::MtextSession>();
    if (!session) return false;
    draft.kind = CadAnnotation::Kind::Mtext;
    draft.boxMinX = std::min(session->x1, session->x2);
    draft.boxMaxX = std::max(session->x1, session->x2);
    draft.boxMinY = std::min(session->y1, session->y2);
    draft.boxMaxY = std::max(session->y1, session->y2);
    draft.insX = draft.boxMinX;
    draft.insY = draft.boxMaxY;
    draft.insZ = CadCommitElevation(st);
    draft.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
    draft.styleName = st.drawing.activeTextStyleName;
    if (const auto* style = TextStyles::Find(st.drawing.textStyles, draft.styleName)) TextStyles::RebakeAnnotation(draft, *style);
    target = &draft;
  }
  if (!target) return false;
  CadAnnotation a = *target;
  if (const auto* style = TextStyles::Find(st.drawing.textStyles, a.styleName)) {
    const float height = a.plottedHeightInches;
    TextStyles::RebakeAnnotation(a, *style);
    if (style->heightInches == 0) a.plottedHeightInches = height;
  }
  if (m_TextEdit.heightWorld > 0) a.plottedHeightInches = static_cast<float>(m_TextEdit.heightWorld / m_TextEdit.unitsPerInch);
  const bool paper = st.mtextRichEditorPaper;
  float unitsPerInch = 1.f;
  if (!paper) {
    unitsPerInch = AnnotativeModelUnitsPerPlottedInch(a, nullptr, st.drawing.modelUnitsPerPlottedInch,
                                                       &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
    a = CadAnnotationAsDrawn(a, nullptr, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                             st.currentAnnotationScaleIndex);
  }
  const double textWorld = paper ? a.plottedHeightInches : CadAnnotationHeightWorld(a, unitsPerInch);
  if (!(textWorld > 0) || !std::isfinite(textWorld)) return false;
  const Camera camera = paper ? CadSheetCamera(st) : CadViewCamera(st);
  const auto project = [&](double x, double y, double z) {
    float sx = 0, sy = 0;
    camera.WorldToScreen(x, y, z, static_cast<float>(m_Viewport->width()), static_cast<float>(m_Viewport->height()), &sx, &sy);
    return QPointF(sx, sy);
  };
  const bool mtext = a.kind == CadAnnotation::Kind::Mtext;
  const double x = mtext ? a.boxMinX : a.insX, y = mtext ? a.boxMaxY : a.insY + textWorld;
  const QPointF origin = project(x, y, a.insZ);
  const QPointF along = project(x + textWorld, y, a.insZ);
  const double pxPerWorld = std::hypot(along.x() - origin.x(), along.y() - origin.y()) / textWorld;
  if (!std::isfinite(pxPerWorld) || pxPerWorld <= 0) return false;
  out->topLeft = origin;
  out->fontPx = textWorld * pxPerWorld;
  out->widthPx = mtext ? std::max(1.0, (a.boxMaxX - a.boxMinX) * pxPerWorld) : 0.0;
  out->family = a.fontFamily;
  out->unitsPerInch = unitsPerInch;
  out->heightWorld = textWorld;
  out->attach = std::clamp(m_TextEdit.attach > 0 ? m_TextEdit.attach : a.mtextAttach, 1, 9);
  out->styleName = a.styleName;
  out->annotative = a.annotative;
  EntityAttributes attrs;
  attrs.layer = st.drawing.currentLayer;
  if (const EntityAttributes* own = MtextRichEditorTargetAttrs(st)) attrs = *own;
  const CadLayerRow* layer = FindDrawingLayerRowCi(st, attrs.layer.empty() ? std::string("0") : attrs.layer);
  float rgba[4] = {1, 1, 1, 1};
  ResolveEntityRgbaForViewport(attrs, layer, 1, 1, 1, rgba);
  out->ink = QColor::fromRgbF(rgba[0], rgba[1], rgba[2]);
  out->paper = paper;
  return true;
}

void EditorWindow::OpenInPlaceTextEditor() {
  if (m_InPlaceText) return;
  InPlaceFrame frame;
  m_TextEdit = {};
  if (!InPlaceTextFrame(&frame)) {
    CancelMtextRichEditor(m_State, &m_Log);
    return;
  }
  m_TextDialogOpen = true;
  m_TextEdit.unitsPerInch = frame.unitsPerInch;
  auto* edit = new InPlaceText(m_Viewport);
  edit->setObjectName("mtextInPlaceEditor");
  edit->plain = m_State.mtextRichEditorPlain;
  edit->setAcceptRichText(false);
  edit->setFrameShape(QFrame::NoFrame);
  edit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  edit->setLineWrapMode(edit->plain ? QTextEdit::NoWrap : QTextEdit::FixedPixelWidth);
  edit->document()->setDocumentMargin(2);
  const QColor accent(QtAccentFor(!frame.paper).strong);
  edit->setStyleSheet(QString("QTextEdit#mtextInPlaceEditor { background:%1; border:1px solid %2; }")
                          .arg(frame.paper ? "rgba(255,255,255,215)" : "rgba(14,17,20,190)", accent.name()));
  QPalette palette = edit->palette();
  palette.setColor(QPalette::Text, frame.paper ? QColor("#20252a") : frame.ink);
  palette.setColor(QPalette::Highlight, accent);
  edit->setPalette(palette);
  if (edit->plain) edit->setPlainText(QString::fromUtf8(m_State.mtextRichEditorBuf.c_str()));
  else PopulateQtText(*edit->document(), static_cast<float>(frame.fontPx), m_State.mtextRichEditorBuf, frame.family,
                      palette.color(QPalette::Text), true);
  edit->document()->setModified(false);
  edit->commit = [this] { CloseInPlaceTextEditor(true); };
  edit->findReplace = [this] { ShowTextFindReplace(); };
  edit->Format = [this, edit](const std::function<void(QTextCharFormat&)>& change) {
    ChangeFormat(edit, change);
    SyncTextEditorRibbon();
  };
  edit->cancel = [this] {
    if (m_InPlaceText && m_InPlaceText->document()->isModified()) {
      const auto answer = QMessageBox::question(this, "Text Editor", "Save the changes to the text?",
          QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
      if (answer == QMessageBox::Cancel) return;
      CloseInPlaceTextEditor(answer == QMessageBox::Save);
      return;
    }
    CloseInPlaceTextEditor(false);
  };
  connect(edit, &QTextEdit::textChanged, this, [this] { PlaceInPlaceTextEditor(); });
  connect(edit, &QTextEdit::currentCharFormatChanged, this, [this] { SyncTextEditorRibbon(); });
  connect(edit, &QTextEdit::cursorPositionChanged, this, [this] { SyncTextEditorRibbon(); });
  m_InPlaceText = edit;
  m_Viewport->installEventFilter(this);
  PlaceInPlaceTextEditor();
  edit->show();
  edit->setFocus();
  edit->moveCursor(QTextCursor::End);
  RefreshRibbon();
  SyncTextEditorRibbon();
  m_Viewport->update();
}

void EditorWindow::PlaceInPlaceTextEditor() {
  if (!m_InPlaceText) return;
  InPlaceFrame frame;
  if (!InPlaceTextFrame(&frame)) return;
  // Tiny text is shown larger while it is edited, its box with it.
  const double grow = std::max(1.0, kMinEditorFontPx / std::max(frame.fontPx, 1e-6));
  const double fontPx = frame.fontPx * grow;
  QTextDocument* document = m_InPlaceText->document();
  const QFont font = QtCapHeightFont(frame.family, static_cast<float>(fontPx));
  if (document->defaultFont() != font) document->setDefaultFont(font);
  QTextOption option = document->defaultTextOption();
  const int column = (frame.attach - 1) % 3;
  const Qt::Alignment align = column == 1 ? Qt::AlignHCenter : column == 2 ? Qt::AlignRight : Qt::AlignLeft;
  if (option.alignment() != align) {
    option.setAlignment(align);
    document->setDefaultTextOption(option);
  }
  const int margin = 2 * static_cast<int>(document->documentMargin()) + 2;
  int width = 0;
  if (frame.widthPx > 0) {
    // The frame's own width: enlarged text wraps sooner, but the box stays where the text will go.
    width = static_cast<int>(std::ceil(frame.widthPx)) + margin;
    width = std::min(width, std::max(static_cast<int>(fontPx * 4), m_Viewport->width() - qRound(frame.topLeft.x())));
    m_InPlaceText->setLineWrapColumnOrWidth(std::max(20, width - margin));
  } else {
    document->adjustSize();
    width = static_cast<int>(std::ceil(document->idealWidth())) + margin + static_cast<int>(fontPx);
  }
  width = std::max(width, static_cast<int>(fontPx * 3));
  const int lineHeight = static_cast<int>(std::ceil(QFontMetricsF(font).lineSpacing()));
  const int height = std::max(lineHeight + margin, static_cast<int>(std::ceil(document->size().height())) + 2);
  const QRect rect(QPoint(qRound(frame.topLeft.x()) - margin / 2, qRound(frame.topLeft.y()) - margin / 2), QSize(width, height));
  if (m_InPlaceText->geometry() != rect) m_InPlaceText->setGeometry(rect);
}

void EditorWindow::CloseInPlaceTextEditor(bool commit) {
  if (!m_InPlaceText) return;
  QPointer<QTextEdit> edit = m_InPlaceText;
  m_InPlaceText = nullptr;
  m_Viewport->removeEventFilter(this);
  const bool plain = m_State.mtextRichEditorPlain;
  if (commit) {
    if (edit->document()->isModified())
      m_State.mtextRichEditorBuf = plain ? edit->toPlainText().toUtf8().toStdString() : QtTextToMtextWire(*edit->document());
    const bool placing = m_State.mtextRichEditorPlacement;
    const std::size_t before = m_State.drawing.cadAnnotations.size();
    CadAnnotation* existing = placing ? nullptr : MtextRichEditorTargetAnnotation(m_State);
    const bool objectChanged = m_TextEdit.heightWorld > 0 || m_TextEdit.attach > 0 || !m_TextEdit.styleName.empty() ||
        m_TextEdit.annotativeSet;
    if (existing && objectChanged && !edit->document()->isModified()) m_State.mtextRichEditorBuf = existing->text;
    CommitMtextRichEditor(m_State, m_Log);
    // The object's own settings from the ribbon go on with the edit, in the same undo step.
    CadAnnotation* annotation = nullptr;
    if (placing && m_State.drawing.cadAnnotations.size() > before) annotation = &m_State.drawing.cadAnnotations.back();
    else if (!placing) annotation = existing;
    if (annotation && objectChanged) {
      if (!m_TextEdit.styleName.empty()) {
        annotation->styleName = m_TextEdit.styleName;
        if (const auto* style = TextStyles::Find(m_State.drawing.textStyles, annotation->styleName)) {
          annotation->ovFont = false;
          TextStyles::RebakeAnnotation(*annotation, *style);
        }
      }
      if (m_TextEdit.annotativeSet) annotation->annotative = m_TextEdit.annotative;
      if (m_TextEdit.heightWorld > 0) {
        annotation->plottedHeightInches = static_cast<float>(m_TextEdit.heightWorld / m_TextEdit.unitsPerInch);
        annotation->ovHeight = true;
      }
      if (m_TextEdit.attach > 0 && annotation->kind == CadAnnotation::Kind::Mtext) annotation->mtextAttach = m_TextEdit.attach;
      if (annotation->kind == CadAnnotation::Kind::Mtext && !m_State.mtextRichEditorPaper) CadMtextFitHeight(m_State, *annotation);
      BumpCadGpuCache(m_State);
    }
  } else {
    CancelMtextRichEditor(m_State, &m_Log);
  }
  m_TextEdit = {};
  m_TextDialogOpen = false;
  if (edit) edit->deleteLater();
  m_Viewport->setFocus();
  Refresh();
}

bool EditorWindow::InPlaceTextEditorEvent(QObject* watched, QEvent* event) {
  if (!m_InPlaceText || watched != m_Viewport) return false;
  if (event->type() == QEvent::Paint || event->type() == QEvent::Resize) {
    PlaceInPlaceTextEditor();
    return false;
  }
  if (event->type() == QEvent::MouseButtonPress) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton && !m_InPlaceText->geometry().contains(mouse->position().toPoint())) {
      CloseInPlaceTextEditor(true);  // a click elsewhere in the drawing keeps the edit, as in AutoCAD
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------------------------------------------
// The Text Editor ribbon tab

void EditorWindow::FillTextEditorPanel(const QString& panelName, QWidget* panel, QGridLayout* grid) {
  const auto tool = [&](const char* objectName, const QString& text, const QString& tip, int row, int col,
                        bool checkable = false) {
    auto* button = new QToolButton(panel);
    button->setObjectName(objectName);
    button->setText(text);
    button->setToolTip(tip);
    button->setAutoRaise(true);
    button->setCheckable(checkable);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedHeight(18);
    grid->addWidget(button, row, col);
    return button;
  };
  const auto edit = [this] { return m_InPlaceText.data(); };
  const auto keepFocus = [this] { if (m_InPlaceText) m_InPlaceText->setFocus(); };
  panel->setStyleSheet("QComboBox, QAbstractSpinBox { padding:1px 6px; min-height:0px; }"
                       "QToolButton { padding:0 5px; }");
  if (panelName == "Style") {
    auto* style = new QComboBox(panel);
    style->setObjectName("textEdStyle");
    style->setToolTip("Text style");
    style->setFixedSize(150, 18);
    style->setFocusPolicy(Qt::NoFocus);
    grid->addWidget(style, 0, 0);
    connect(style, &QComboBox::activated, this, [this, style, keepFocus](int) {
      m_TextEdit.styleName = style->currentText().toStdString();
      if (const auto* found = TextStyles::Find(m_State.drawing.textStyles, m_TextEdit.styleName); found && m_InPlaceText) {
        QTextCharFormat format;
        format.setFontFamilies({QtFontFamilyForCadFont(found->fontFamily)});
        QTextCursor all(m_InPlaceText->document());
        all.select(QTextCursor::Document);
        all.mergeCharFormat(format);
      }
      PlaceInPlaceTextEditor();
      keepFocus();
    });
    auto* annotative = new QCheckBox("Annotative", panel);
    annotative->setObjectName("textEdAnnotative");
    annotative->setFocusPolicy(Qt::NoFocus);
    grid->addWidget(annotative, 1, 0);
    connect(annotative, &QCheckBox::toggled, this, [this, keepFocus](bool on) {
      m_TextEdit.annotativeSet = true;
      m_TextEdit.annotative = on;
      keepFocus();
    });
    auto* height = new QComboBox(panel);
    height->setObjectName("textEdHeight");
    height->setEditable(true);
    height->setToolTip("Text height, in drawing units");
    height->setFixedSize(150, 18);
    grid->addWidget(height, 2, 0);
    connect(height->lineEdit(), &QLineEdit::editingFinished, this, [this, height, keepFocus] {
      bool ok = false;
      const double value = height->currentText().toDouble(&ok);
      if (!ok || !(value > 0) || !std::isfinite(value)) return;
      m_TextEdit.heightWorld = value;
      PlaceInPlaceTextEditor();
      keepFocus();
    });
    connect(height, &QComboBox::activated, height->lineEdit(), &QLineEdit::editingFinished);
    return;
  }
  if (panelName == "Formatting") {
    const auto toggle = [&](const char* name, const QString& text, const QString& tip, int row, int col,
                            std::function<void(QTextCharFormat&, bool)> apply) {
      auto* button = tool(name, text, tip, row, col, true);
      connect(button, &QToolButton::clicked, this, [edit, apply, keepFocus](bool on) {
        if (QTextEdit* e = edit()) ChangeFormat(e, [&](QTextCharFormat& f) { apply(f, on); });
        keepFocus();
      });
      QFont font = button->font();
      if (text == "B") font.setBold(true);
      if (text == "I") font.setItalic(true);
      if (text == "U") font.setUnderline(true);
      button->setFont(font);
      return button;
    };
    toggle("textEdBold", "B", "Bold (Ctrl+B)", 0, 0, [](QTextCharFormat& f, bool on) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
    toggle("textEdItalic", "I", "Italic (Ctrl+I)", 0, 1, [](QTextCharFormat& f, bool on) { f.setFontItalic(on); });
    toggle("textEdUnderline", "U", "Underline (Ctrl+U)", 0, 2, [](QTextCharFormat& f, bool on) { f.setFontUnderline(on); });
    toggle("textEdCaps", "ABC", "All caps: shown in capitals, typed casing kept", 0, 3,
           [](QTextCharFormat& f, bool on) { f.setFontCapitalization(on ? QFont::AllUppercase : QFont::MixedCase); });
    auto* family = new QFontComboBox(panel);
    family->setObjectName("textEdFont");
    family->setToolTip("Font for the selected text");
    family->setFixedSize(170, 18);
    family->setFocusPolicy(Qt::NoFocus);
    grid->addWidget(family, 1, 0, 1, 4);
    connect(family, &QFontComboBox::activated, this, [edit, family, keepFocus](int) {
      if (QTextEdit* e = edit()) ChangeFormat(e, [&](QTextCharFormat& f) { f.setFontFamilies({family->currentFont().family()}); });
      keepFocus();
    });
    auto* color = tool("textEdColor", "Color", "Color of the selected text", 2, 0);
    grid->addWidget(color, 2, 0, 1, 2);
    connect(color, &QToolButton::clicked, this, [this, edit, keepFocus] {
      QTextEdit* e = edit();
      if (!e) return;
      const QBrush brush = e->currentCharFormat().foreground();
      std::string storage = brush.style() == Qt::NoBrush ? std::string("ByLayer")
                                                         : "#" + brush.color().name().mid(1).toUpper().toStdString();
      if (!PickCadColor(this, "Text color", &storage, true)) { keepFocus(); return; }
      QColor chosen;
      const bool inherit = !CadColorOf(storage, &chosen);
      ChangeFormat(e, [&](QTextCharFormat& f) {
        if (inherit) f.clearForeground();
        else f.setForeground(chosen);
      });
      keepFocus();
    });
    auto* textCase = tool("textEdCase", "Aa", "Change case of the selection", 2, 2);
    grid->addWidget(textCase, 2, 2, 1, 2);
    auto* caseMenu = new QMenu(textCase);
    connect(caseMenu->addAction("UPPERCASE"), &QAction::triggered, this, [edit, keepFocus] {
      if (QTextEdit* e = edit()) ChangeText(e, [](const QString& s) { return s.toUpper(); });
      keepFocus();
    });
    connect(caseMenu->addAction("lowercase"), &QAction::triggered, this, [edit, keepFocus] {
      if (QTextEdit* e = edit()) ChangeText(e, [](const QString& s) { return s.toLower(); });
      keepFocus();
    });
    textCase->setMenu(caseMenu);
    textCase->setPopupMode(QToolButton::InstantPopup);
    return;
  }
  if (panelName == "Paragraph") {
    auto* justify = tool("textEdJustify", "Justification", "Where the text hangs from its insertion point", 0, 0);
    auto* menu = new QMenu(justify);
    const char* names[] = {"Top Left", "Top Center", "Top Right", "Middle Left", "Middle Center", "Middle Right",
                           "Bottom Left", "Bottom Center", "Bottom Right"};
    for (int i = 0; i < 9; ++i) {
      auto* action = menu->addAction(names[i]);
      action->setCheckable(true);
      action->setData(i + 1);
      connect(action, &QAction::triggered, this, [this, i, keepFocus] {
        m_TextEdit.attach = i + 1;
        PlaceInPlaceTextEditor();
        SyncTextEditorRibbon();
        keepFocus();
      });
    }
    justify->setMenu(menu);
    justify->setPopupMode(QToolButton::InstantPopup);
    return;
  }
  if (panelName == "Insert") {
    auto* symbol = tool("textEdSymbol", "Symbol", "Insert a symbol at the caret", 0, 0);
    auto* menu = new QMenu(symbol);
    for (const Symbol& s : kSymbols) {
      const QString text = QString::fromUtf8(s.text);
      connect(menu->addAction(QString("%1\t%2").arg(s.name, text)), &QAction::triggered, this, [edit, text, keepFocus] {
        if (QTextEdit* e = edit()) e->textCursor().insertText(text);
        keepFocus();
      });
    }
    symbol->setMenu(menu);
    symbol->setPopupMode(QToolButton::InstantPopup);
    return;
  }
  if (panelName == "Tools") {
    auto* find = tool("textEdFind", "Find and Replace", "Find and replace text in this object (Ctrl+R)", 0, 0);
    connect(find, &QToolButton::clicked, this, [this] { ShowTextFindReplace(); });
    return;
  }
  if (panelName == "Options") {
    auto* undo = tool("textEdUndo", "Undo", "Undo (Ctrl+Z)", 0, 0);
    auto* redo = tool("textEdRedo", "Redo", "Redo (Ctrl+Y)", 1, 0);
    connect(undo, &QToolButton::clicked, this, [edit, keepFocus] { if (QTextEdit* e = edit()) e->undo(); keepFocus(); });
    connect(redo, &QToolButton::clicked, this, [edit, keepFocus] { if (QTextEdit* e = edit()) e->redo(); keepFocus(); });
    return;
  }
  if (panelName == "Close") {
    auto* close = new QToolButton(panel);
    close->setObjectName("textEdClose");
    close->setText("Close\nText Editor");
    close->setToolTip("Keep the edit and close the editor (Ctrl+Enter)");
    close->setAutoRaise(true);
    close->setFocusPolicy(Qt::NoFocus);
    close->setFixedHeight(56);
    grid->addWidget(close, 0, 0, 3, 1);
    connect(close, &QToolButton::clicked, this, [this] { CloseInPlaceTextEditor(true); });
  }
}

void EditorWindow::SyncTextEditorRibbon() {
  QTextEdit* edit = m_InPlaceText.data();
  if (!edit) return;
  const QTextCharFormat format = edit->currentCharFormat();
  const auto check = [this](const char* name, bool on) {
    if (auto* button = findChild<QToolButton*>(name)) {
      const QSignalBlocker block(button);
      button->setChecked(on);
    }
  };
  check("textEdBold", format.fontWeight() >= QFont::Bold);
  check("textEdItalic", format.fontItalic());
  check("textEdUnderline", format.fontUnderline());
  check("textEdCaps", format.fontCapitalization() == QFont::AllUppercase);
  InPlaceFrame frame;
  const bool haveFrame = InPlaceTextFrame(&frame);
  if (auto* family = findChild<QFontComboBox*>("textEdFont")) {
    const QSignalBlocker block(family);
    const QStringList families = format.fontFamilies().toStringList();
    family->setCurrentFont(QFont(!families.isEmpty() ? families.front()
                                                     : haveFrame ? QtFontFamilyForCadFont(frame.family) : QString()));
  }
  if (auto* style = findChild<QComboBox*>("textEdStyle"); style && haveFrame) {
    const QSignalBlocker block(style);
    style->clear();
    for (const TextStyle& s : m_State.drawing.textStyles) style->addItem(QString::fromStdString(s.name));
    style->setCurrentText(QString::fromStdString(m_TextEdit.styleName.empty() ? frame.styleName : m_TextEdit.styleName));
  }
  if (auto* annotative = findChild<QCheckBox*>("textEdAnnotative"); annotative && haveFrame) {
    const QSignalBlocker block(annotative);
    annotative->setChecked(m_TextEdit.annotativeSet ? m_TextEdit.annotative : frame.annotative);
  }
  if (auto* height = findChild<QComboBox*>("textEdHeight"); height && haveFrame && !height->lineEdit()->hasFocus()) {
    const QSignalBlocker block(height);
    if (height->count() == 0)
      for (double h : {0.08, 0.1, 0.125, 0.15, 0.2, 0.25, 0.3, 0.5, 1.0, 2.0, 2.5, 3.0, 5.0, 10.0})
        height->addItem(QString::number(h * frame.unitsPerInch / (frame.paper ? 1.0 : 1.0), 'g', 6));
    height->setEditText(QString::number(frame.heightWorld, 'g', 6));
  }
  if (auto* justify = findChild<QToolButton*>("textEdJustify"); justify && justify->menu() && haveFrame)
    for (QAction* action : justify->menu()->actions()) action->setChecked(action->data().toInt() == frame.attach);
  if (auto* undo = findChild<QToolButton*>("textEdUndo")) undo->setEnabled(edit->document()->isUndoAvailable());
  if (auto* redo = findChild<QToolButton*>("textEdRedo")) redo->setEnabled(edit->document()->isRedoAvailable());
}

void EditorWindow::ShowTextFindReplace() {
  QTextEdit* edit = m_InPlaceText.data();
  if (!edit) return;
  QDialog dialog(this);
  dialog.setWindowTitle("Find and Replace");
  auto* layout = new QGridLayout(&dialog);
  auto* find = new QLineEdit(edit->textCursor().selectedText(), &dialog);
  auto* replace = new QLineEdit(&dialog);
  auto* matchCase = new QCheckBox("Match case", &dialog);
  auto* wholeWord = new QCheckBox("Find whole words only", &dialog);
  layout->addWidget(new QLabel("Find what:"), 0, 0);
  layout->addWidget(find, 0, 1);
  layout->addWidget(new QLabel("Replace with:"), 1, 0);
  layout->addWidget(replace, 1, 1);
  layout->addWidget(matchCase, 2, 1);
  layout->addWidget(wholeWord, 3, 1);
  auto* status = new QLabel(&dialog);
  layout->addWidget(status, 4, 0, 1, 2);
  auto* buttons = new QDialogButtonBox(&dialog);
  auto* next = buttons->addButton("Find Next", QDialogButtonBox::ActionRole);
  auto* one = buttons->addButton("Replace", QDialogButtonBox::ActionRole);
  auto* all = buttons->addButton("Replace All", QDialogButtonBox::ActionRole);
  buttons->addButton(QDialogButtonBox::Close);
  layout->addWidget(buttons, 5, 0, 1, 2);
  const auto flags = [&] {
    QTextDocument::FindFlags f;
    if (matchCase->isChecked()) f |= QTextDocument::FindCaseSensitively;
    if (wholeWord->isChecked()) f |= QTextDocument::FindWholeWords;
    return f;
  };
  const auto findNext = [&] {
    if (find->text().isEmpty()) return false;
    if (edit->find(find->text(), flags())) return true;
    edit->moveCursor(QTextCursor::Start);  // wrap round once
    const bool found = edit->find(find->text(), flags());
    status->setText(found ? QString() : "Not found.");
    return found;
  };
  const auto selectionMatches = [&] {
    const QString selected = edit->textCursor().selectedText();
    return !selected.isEmpty() && selected.compare(find->text(), matchCase->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive) == 0;
  };
  connect(next, &QPushButton::clicked, &dialog, [&] { findNext(); });
  connect(one, &QPushButton::clicked, &dialog, [&] {
    if (selectionMatches()) edit->textCursor().insertText(replace->text());
    findNext();
  });
  connect(all, &QPushButton::clicked, &dialog, [&] {
    if (find->text().isEmpty()) return;
    QTextCursor cursor(edit->document());
    cursor.beginEditBlock();
    int count = 0;
    for (QTextCursor hit = edit->document()->find(find->text(), 0, flags()); !hit.isNull();
         hit = edit->document()->find(find->text(), hit, flags())) {
      hit.insertText(replace->text());
      ++count;
    }
    cursor.endEditBlock();
    status->setText(QString("%1 replaced.").arg(count));
  });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.exec();
  edit->setFocus();
}

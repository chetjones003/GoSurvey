// The in-place text editor (issue #1624): MTEXT and TEXT are edited where they stand in the drawing, as in
// AutoCAD, with a contextual Text Editor ribbon tab for MTEXT. Typing goes to a QTextEdit laid over the text's
// frame; Ctrl+Enter, Close Text Editor or a click elsewhere in the drawing keeps the edit.

#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"
#include "QtText.hpp"
#include "TextEditOps.hpp"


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
#include <QSettings>
#include <QTextList>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

constexpr double kMinEditorFontPx = 13.0;  // smaller text is enlarged while it is edited, as AutoCAD does

/// The editor box. Keys that end the edit go to the window; the wheel still zooms the drawing behind it.
class InPlaceText final : public QTextEdit {
public:
  explicit InPlaceText(QWidget* parent) : QTextEdit(parent) {}
  std::function<void()> commit, findReplace;
  std::function<void(const std::function<void(QTextCharFormat&)>&)> Format;
  bool plain = false;

protected:
  void keyPressEvent(QKeyEvent* event) override {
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
    if (!plain && (enter || event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab)) {
      QTextCursor cursor = textCursor();
      if (QTextList* current = cursor.currentList()) {
        const QTextBlock block = cursor.block();
        if (enter && block.text().isEmpty() && !cursor.hasSelection() &&
            !(event->modifiers() & Qt::ShiftModifier)) {
          cursor.beginEditBlock();
          current->remove(block);
          QTextBlockFormat format = cursor.blockFormat();
          format.setIndent(0);
          cursor.setBlockFormat(format);
          cursor.endEditBlock();
          setTextCursor(cursor);
          return;
        }
        if (!enter) {
          QTextListFormat format = current->format();
          const int oldIndent = format.indent();
          const bool outdent = event->key() == Qt::Key_Backtab || (event->modifiers() & Qt::ShiftModifier);
          format.setIndent(std::clamp(oldIndent + (outdent ? -1 : 1), 1, 9));
          if (oldIndent == format.indent()) return;
          cursor.beginEditBlock();
          QTextList* adjacent = nullptr;
          for (QTextBlock previous = block.previous(); previous.isValid(); previous = previous.previous()) {
            QTextList* list = previous.textList();
            if (!list || list->format().indent() < format.indent()) break;
            if (list->format().indent() == format.indent()) {
              if (list->format().style() == format.style()) adjacent = list;
              break;
            }
          }
          if (adjacent) adjacent->add(block);
          else cursor.createList(format);
          cursor.endEditBlock();
          setTextCursor(cursor);
          return;
        }
      }
    }
    if (!plain && event->key() == Qt::Key_Space && event->modifiers() == Qt::NoModifier) {
      QTextCursor cursor = textCursor();
      const QTextBlock block = cursor.block();
      const QString prefix = block.text();
      if (!cursor.hasSelection() && !block.textList() && cursor.positionInBlock() == prefix.size()) {
        const bool bullet = prefix == QStringLiteral("-") || prefix == QStringLiteral("*");
        const bool numbered = !prefix.isEmpty() && std::all_of(prefix.cbegin(), prefix.cend(), [](QChar c) { return c.isDigit(); });
        if (bullet || numbered) {
          cursor.beginEditBlock();
          // Select only the marker. BlockUnderCursor also selects the preceding paragraph break.
          cursor.setPosition(block.position(), QTextCursor::KeepAnchor);
          cursor.removeSelectedText();
          QTextListFormat list;
          list.setStyle(bullet ? QTextListFormat::ListDisc : QTextListFormat::ListDecimal);
          cursor.createList(list);
          cursor.endEditBlock();
          setTextCursor(cursor);
          return;
        }
      }
    }
    if ((event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == 0 &&
        !event->text().isEmpty() && property("textUppercase").toBool()) {
      QKeyEvent uppercase(event->type(), event->key(), event->modifiers(), event->text().toUpper(),
                          event->isAutoRepeat(), static_cast<quint16>(event->count()));
      QTextEdit::keyPressEvent(&uppercase);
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
    const double height = a.plottedHeightInches;
    TextStyles::RebakeAnnotation(a, *style);
    if (style->heightInches == 0) a.plottedHeightInches = height;
  }
  if (m_TextEdit.heightWorld > 0) a.plottedHeightInches = m_TextEdit.heightWorld / m_TextEdit.unitsPerInch;
  const bool paper = st.mtextRichEditorPaper;
  double unitsPerInch = 1.0;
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
  if (mtext && m_TextEdit.widthWorld > 0) {
    CadMtextSyncInsertion(a);
    CadMtextPlaceFrame(a, m_TextEdit.widthWorld, CadMtextFrameHeight(a));
  }
  const double baselineLift = paper ? 0.0 : textWorld;
  const double x = mtext ? a.boxMinX : a.insX - baselineLift * std::sin(a.rotationRad);
  const double y = mtext ? a.boxMaxY : a.insY + baselineLift * std::cos(a.rotationRad);
  const auto top = CadAnnotationPlaneToLocal(a, x, y);
  const auto beside = CadAnnotationPlaneToLocal(a, x + textWorld * std::cos(a.rotationRad),
                                                y + textWorld * std::sin(a.rotationRad));
  const QPointF origin = project(top.x, top.y, top.z);
  const QPointF along = project(beside.x, beside.y, beside.z);
  const double pxPerWorld = std::hypot(along.x() - origin.x(), along.y() - origin.y()) / textWorld;
  if (!std::isfinite(pxPerWorld) || pxPerWorld <= 0) return false;
  out->topLeft = origin;
  out->fontPx = textWorld * pxPerWorld;
  const double widthWorld = CadMtextFrameWidth(a);
  out->widthPx = mtext ? std::max(1.0, widthWorld * pxPerWorld) : 0.0;
  out->pxPerWorld = pxPerWorld;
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
  edit->setCursor(Qt::IBeamCursor);
  edit->plain = m_State.mtextRichEditorPlain;
  edit->setProperty("textUppercase", QSettings().value("editor/textUppercase", false).toBool());
  edit->setAcceptRichText(false);
  edit->setFrameShape(QFrame::NoFrame);
  edit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  edit->setLineWrapMode(edit->plain ? QTextEdit::NoWrap : QTextEdit::FixedPixelWidth);
  edit->document()->setDocumentMargin(2);
  const QColor accent(QtAccentFor(!frame.paper).strong);
  const QColor border = edit->plain ? palette().color(QPalette::Mid) : accent;
  edit->setStyleSheet(QString("QTextEdit#mtextInPlaceEditor { background:%1; border:1px solid %2; }")
                          .arg(frame.paper ? "rgba(255,255,255,215)" : "rgba(14,17,20,190)", border.name()));
  QPalette palette = edit->palette();
  palette.setColor(QPalette::Text, frame.paper ? QColor("#20252a") : frame.ink);
  palette.setColor(QPalette::Highlight, edit->plain ? QColor(QtAccentFor(!frame.paper).tint) : accent);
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
  connect(edit, &QTextEdit::textChanged, this, [this] { PlaceInPlaceTextEditor(); });
  connect(edit, &QTextEdit::currentCharFormatChanged, this, [this] { SyncTextEditorRibbon(); });
  connect(edit, &QTextEdit::cursorPositionChanged, this, [this] { SyncTextEditorRibbon(); });
  m_InPlaceText = edit;
  if (!edit->plain) BuildTextFormattingToolbar();
  m_Viewport->installEventFilter(this);
  PlaceInPlaceTextEditor();
  edit->show();
  if (m_TextRuler && m_TextRuler->isVisible()) m_TextRuler->raise();
  if (m_TextToolbar && m_TextToolbar->isVisible()) m_TextToolbar->raise();
  edit->setFocus();
  if (edit->plain || m_State.mtextRichEditorMultileaderJustPlaced) edit->selectAll();
  else edit->moveCursor(QTextCursor::End);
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
  if (document->defaultFont() != font) {
    document->setDefaultFont(font);
    QtRescaleRuns(*document);  // sized runs follow
  }
  QTextOption option = document->defaultTextOption();
  const int column = (frame.attach - 1) % 3;
  const Qt::Alignment align = column == 1 ? Qt::AlignHCenter : column == 2 ? Qt::AlignRight : Qt::AlignLeft;
  if (option.alignment() != align) {
    option.setAlignment(align);
    document->setDefaultTextOption(option);
  }
  const int margin = 2 * static_cast<int>(document->documentMargin()) + 2;
  int width = 0;
  int left = qRound(frame.topLeft.x()) - margin / 2;
  if (frame.widthPx > 0) {
    // The frame's own width: enlarged text wraps sooner, but the box stays where the text will go.
    width = static_cast<int>(std::ceil(frame.widthPx)) + margin;
    if (column == 2) {
      // Right-aligned box (e.g., left-side multileader): keep the right edge pinned at the dogleg end.
      const int minW = static_cast<int>(fontPx * 4);
      const int right = std::min(left + width, std::max(minW, m_Viewport->width() - 4));
      width = std::clamp(width, minW, std::max(minW, right - 4));
      left = right - width;
    } else {
      width = std::min(width, std::max(static_cast<int>(fontPx * 4), m_Viewport->width() - qRound(frame.topLeft.x())));
    }
    m_InPlaceText->setLineWrapColumnOrWidth(std::max(20, width - margin));
  } else {
    width = static_cast<int>(std::ceil(QFontMetricsF(font).horizontalAdvance(m_InPlaceText->toPlainText()))) + margin + 4;
  }
  width = std::max(width, static_cast<int>(fontPx * (frame.widthPx > 0 ? 3 : 1)));
  const int lineHeight = static_cast<int>(std::ceil(QFontMetricsF(font).lineSpacing()));
  const int height = std::max(lineHeight + margin + 4, static_cast<int>(std::ceil(document->size().height())) + 4);
  const QRect rect(QPoint(left, qRound(frame.topLeft.y()) - margin / 2), QSize(width, height));
  if (m_InPlaceText->geometry() != rect) m_InPlaceText->setGeometry(rect);
  PlaceTextFormattingToolbar(rect, fontPx);
}

void EditorWindow::CloseInPlaceTextEditor(bool commit) {
  if (!m_InPlaceText) return;
  QPointer<QTextEdit> edit = m_InPlaceText;
  m_InPlaceText = nullptr;
  m_Viewport->removeEventFilter(this);
  if (m_TextToolbar) m_TextToolbar->deleteLater();
  if (m_TextRuler) m_TextRuler->deleteLater();
  const bool plain = m_State.mtextRichEditorPlain;
  if (commit) {
    if (edit->document()->isModified())
      m_State.mtextRichEditorBuf = plain ? edit->toPlainText().toUtf8().toStdString() : QtTextToMtextWire(*edit->document());
    const bool placing = m_State.mtextRichEditorPlacement;
    const std::size_t before = m_State.drawing.cadAnnotations.size();
    CadAnnotation* existing = placing ? nullptr : MtextRichEditorTargetAnnotation(m_State);
    const bool objectChanged = m_TextEdit.heightWorld > 0 || m_TextEdit.attach > 0 || !m_TextEdit.styleName.empty() ||
        m_TextEdit.annotativeSet || m_TextEdit.widthWorld > 0;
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
        annotation->plottedHeightInches = m_TextEdit.heightWorld / m_TextEdit.unitsPerInch;
        annotation->ovHeight = true;
      }
      if (m_TextEdit.attach > 0 && annotation->kind == CadAnnotation::Kind::Mtext) annotation->mtextAttach = m_TextEdit.attach;
      if (m_TextEdit.widthWorld > 0 && annotation->kind == CadAnnotation::Kind::Mtext) {  // the ruler's width
        const double shown = m_State.mtextRichEditorPaper ? 1.f : CadMtextModelDisplayFactor(m_State, *annotation);
        CadMtextSyncInsertion(*annotation);
        CadMtextPlaceFrame(*annotation, m_TextEdit.widthWorld / std::max(shown, 1e-6),
                           CadMtextFrameHeight(*annotation));
      }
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
  if (!m_InPlaceText) return false;
  // The window filter sees Escape before the editor widget or the drafting command does.
  if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) &&
      !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
    auto* key = static_cast<QKeyEvent*>(event);
    auto* widget = qobject_cast<QWidget*>(watched);
    if (key->key() == Qt::Key_Escape && widget && widget->window() == this) {
      key->accept();
      if (event->type() == QEvent::ShortcutOverride || key->isAutoRepeat()) return true;
      const bool objectChanged = m_TextEdit.heightWorld > 0 || m_TextEdit.attach > 0 || !m_TextEdit.styleName.empty() ||
          m_TextEdit.annotativeSet || m_TextEdit.widthWorld > 0;
      const auto answer = m_InPlaceText->document()->isModified() || objectChanged
          ? QMessageBox::question(this, "Text Editor", "Save the changes to the text?",
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save)
          : QMessageBox::Discard;
      if (answer == QMessageBox::Cancel) {
        if (m_InPlaceText) m_InPlaceText->setFocus();
      } else {
        CloseInPlaceTextEditor(answer == QMessageBox::Save);
      }
      return true;
    }
  }
  if (watched != m_Viewport) return false;
  if (event->type() == QEvent::Paint || event->type() == QEvent::Resize) {
    PlaceInPlaceTextEditor();
    return false;
  }
  if (event->type() == QEvent::MouseButtonPress) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const QPoint pt = mouse->position().toPoint();
    const bool onOverlay = m_InPlaceText->geometry().contains(pt) ||
        (m_TextToolbar && m_TextToolbar->isVisible() && m_TextToolbar->geometry().contains(pt)) ||
        (m_TextRuler && m_TextRuler->isVisible() && m_TextRuler->geometry().contains(pt));
    if (mouse->button() == Qt::LeftButton && !onOverlay) {
      CloseInPlaceTextEditor(true);  // a click elsewhere in the drawing keeps the edit, as in AutoCAD
      return true;
    }
  }
  return false;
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

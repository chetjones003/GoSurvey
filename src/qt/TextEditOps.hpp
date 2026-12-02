#pragma once
// Formatting operations shared by the in-place text editor's ribbon tab, its floating toolbar and its keys
// (issue #1624).

#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextFragment>

#include <algorithm>
#include <functional>

/// Every fragment of the selection gets \p change; with no selection, the format typing continues in.
inline void ChangeFormat(QTextEdit* edit, const std::function<void(QTextCharFormat&)>& change) {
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
inline void ChangeText(QTextEdit* edit, const std::function<QString(const QString&)>& convert) {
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

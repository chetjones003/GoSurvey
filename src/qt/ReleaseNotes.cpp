#include "GoSurvey/Qt/ReleaseNotes.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"
#include <QApplication>
#include <QEvent>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QUrl>

std::vector<ReleaseNotesPage> SplitReleaseNotes(const QString& markdown) {
  static const QRegularExpression versionHeading(R"(^## New in (beta )?(\S+)\s*$)");
  static const QRegularExpression rule(R"(^-{3,}\s*$)");
  std::vector<ReleaseNotesPage> pages;
  ReleaseNotesPage general;
  bool inVersion = false;
  for (const QString& line : markdown.split('\n')) {
    if (const auto match = versionHeading.match(line); match.hasMatch()) {
      pages.push_back({match.captured(2), !match.captured(1).isEmpty(), {}});
      inVersion = true;
      continue;
    }
    if (line.startsWith("## ")) inVersion = false;
    // The dialog names the product, and its pages do the job of the rules between sections.
    if (line.startsWith("# ") || rule.match(line).hasMatch()) continue;
    (inVersion ? pages.back() : general).markdown += line + '\n';
  }
  if (!general.markdown.trimmed().isEmpty()) pages.push_back(std::move(general));
  return pages;
}

ReleaseNotesBrowser::ReleaseNotesBrowser(QWidget* parent) : QTextBrowser(parent) {
  // The card around it is the frame; the text keeps only a focus outline, for keyboard scrolling.
  setStyleSheet("QTextBrowser { background:transparent; border-color:transparent; }");
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setOpenExternalLinks(true);
  document()->setIndentWidth(16);
}

void ReleaseNotesBrowser::SetNotes(const QString& markdown) {
  setMarkdown(markdown);
  ApplyFormats();
  moveCursor(QTextCursor::Start);
}

void ReleaseNotesBrowser::changeEvent(QEvent* event) {
  QTextBrowser::changeEvent(event);
  if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) ApplyFormats();
}

QVariant ReleaseNotesBrowser::loadResource(int type, const QUrl& name) {
  if (type != QTextDocument::ImageResource || name.scheme() != "whats-new") return QTextBrowser::loadResource(type, name);
  QImage image(QtAsset("whats-new/" + QFileInfo(name.path()).fileName()));
  if (image.width() > 440) image = image.scaledToWidth(440, Qt::SmoothTransformation);
  return image;
}

void ReleaseNotesBrowser::ApplyFormats() {
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QColor heading(QtAccentFor(dark).link), lead(QtNeutral(dark, 20)), body(QtNeutral(dark, 16, 15));
  for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
    QTextCursor cursor(block);
    QTextBlockFormat format = block.blockFormat();
    const bool isHeading = format.headingLevel() > 0;
    format.setTopMargin(isHeading && block != document()->begin() ? 14 : 0);
    format.setBottomMargin(isHeading ? 5 : block.textList() ? 5 : 8);
    // A proportional line height would scale a picture's line too.
    if (!isHeading && !block.text().contains(QChar::ObjectReplacementCharacter))
      format.setLineHeight(118, QTextBlockFormat::ProportionalHeight);
    cursor.setBlockFormat(format);

    if (isHeading) {
      QTextCharFormat text;
      text.setFontPointSize(11);
      text.setFontWeight(QFont::DemiBold);
      text.setForeground(heading);
      text.setProperty(QTextFormat::FontSizeAdjustment, 0);  // Markdown headings also carry a relative size.
      cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
      cursor.mergeCharFormat(text);
      continue;
    }
    // The block's own format colours the bullet.
    QTextCharFormat bullet;
    bullet.setForeground(body);
    cursor.mergeBlockCharFormat(bullet);
    // Collected first: restyling merges fragments.
    struct Run { int position, length; QTextCharFormat format; };
    std::vector<Run> runs;
    for (auto it = block.begin(); !it.atEnd(); ++it)
      runs.push_back({it.fragment().position(), it.fragment().length(), it.fragment().charFormat()});
    for (const Run& run : runs) {
      if (run.format.isImageFormat()) continue;
      QTextCharFormat text;
      text.setForeground(run.format.isAnchor() ? heading : run.format.fontWeight() > QFont::Normal ? lead : body);
      cursor.setPosition(run.position);
      cursor.setPosition(run.position + run.length, QTextCursor::KeepAnchor);
      cursor.mergeCharFormat(text);
    }
  }
}

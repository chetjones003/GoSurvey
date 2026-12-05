#include "QtText.hpp"
#include "GoSurvey/Document/MtextRichSpans.hpp"
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QFileInfo>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextList>
#include <algorithm>
#include <cmath>

namespace {
// The run formats Qt has no exact equivalent for travel as properties, so an edited document writes back what
// it was given (issue #1624).
constexpr int kHeightFactor = QTextFormat::UserProperty + 1;
constexpr int kOblique = QTextFormat::UserProperty + 2;
constexpr int kTracking = QTextFormat::UserProperty + 3;
constexpr int kWidthFactor = QTextFormat::UserProperty + 4;
constexpr int kStack = QTextFormat::UserProperty + 5;
constexpr int kDistribute = QTextFormat::UserProperty + 6;

QTextListFormat::Style ListStyle(const std::string& list) {
  if (list == "number") return QTextListFormat::ListDecimal;
  if (list == "lower") return QTextListFormat::ListLowerAlpha;
  if (list == "upper") return QTextListFormat::ListUpperAlpha;
  return QTextListFormat::ListDisc;
}

const char* ListName(QTextListFormat::Style style) {
  switch (style) {
    case QTextListFormat::ListDecimal: return "number";
    case QTextListFormat::ListLowerAlpha: return "lower";
    case QTextListFormat::ListUpperAlpha: return "upper";
    default: return "bullet";
  }
}

std::string Number(double v) { return QString::number(v, 'g', 6).toStdString(); }

QString NormalizeFontName(QString name) {
  QString normalized;
  normalized.reserve(name.size());
  for (const QChar ch : name)
    if (ch.isLetterOrNumber())
      normalized.append(ch.toCaseFolded());
  return normalized;
}
}

QString QtFontFamilyForCadFont(const std::string& fontName) {
  const QString input = QString::fromUtf8(fontName.c_str()).trimmed();
  if (input.isEmpty() || input.endsWith(QStringLiteral(".shx"), Qt::CaseInsensitive))
    return input;
  const QFileInfo file(input);
  const QString baseName = file.completeBaseName();
  if (baseName.isEmpty())
    return input;
  const QString wanted = NormalizeFontName(baseName);
  if (wanted == QStringLiteral("arial"))
    return QStringLiteral("Arial");
  QFontDatabase database;
  for (const QString& family : database.families())
    if (NormalizeFontName(family) == wanted)
      return family;
  const QString suffix = file.suffix();
  if (suffix.compare(QStringLiteral("ttf"), Qt::CaseInsensitive) == 0 ||
      suffix.compare(QStringLiteral("otf"), Qt::CaseInsensitive) == 0 ||
      suffix.compare(QStringLiteral("ttc"), Qt::CaseInsensitive) == 0)
    return baseName;
  return input;
}

QFont QtCapHeightFont(const std::string& family, float pixels) {
  QFont font(family.empty() ? QStringLiteral("Segoe UI") : QtFontFamilyForCadFont(family));
  const int targetCapHeight = std::clamp(qRound(std::isfinite(pixels) ? pixels : 12), 1, 4096);
  font.setPixelSize(targetCapHeight);
  const qreal capHeight = QFontMetricsF(font).capHeight();
  if (capHeight > 0.0)
    font.setPixelSize(std::clamp(qRound(targetCapHeight * targetCapHeight / capHeight), 1, 4096));
  return font;
}

void PopulateQtText(QTextDocument& document, float pixels, const std::string& wire,
                    const std::string& family, const QColor& color, bool inheritColor) {
  document.clear();
  document.setDocumentMargin(0);
  document.setDefaultFont(QtCapHeightFont(family, pixels));
  // Issue #1685: MTEXT wraps only between words, as AutoCAD does; a word wider than the frame stays whole.
  QTextOption option = document.defaultTextOption();
  option.setWrapMode(QTextOption::WordWrap);
  document.setDefaultTextOption(option);
  QTextCursor cursor(&document);
  std::vector<MtextRichSpan> spans;
  MtextRichBuildSpans(wire, &spans);
  const int basePx = document.defaultFont().pixelSize();
  bool paragraphStart = true;
  for (const auto& span : spans) {
    if (paragraphStart) {  // the paragraph's own alignment and list
      QTextBlockFormat block = cursor.blockFormat();
      switch (span.paraAlign) {
        case 'l': block.setAlignment(Qt::AlignLeft); break;
        case 'c': block.setAlignment(Qt::AlignHCenter); break;
        case 'r': block.setAlignment(Qt::AlignRight); break;
        case 'j': block.setAlignment(Qt::AlignJustify); break;
        case 'd': block.setAlignment(Qt::AlignJustify); block.setProperty(kDistribute, true); break;
        default: break;
      }
      cursor.setBlockFormat(block);
      if (!span.paraList.empty()) {
        QTextListFormat format;
        format.setStyle(ListStyle(span.paraList));
        format.setIndent(span.paraListDepth + 1);
        QTextList* matching = nullptr;
        for (QTextBlock previous = cursor.block().previous(); previous.isValid(); previous = previous.previous()) {
          QTextList* list = previous.textList();
          if (!list || list->format().indent() < format.indent()) break;
          if (list->format().indent() == format.indent()) {
            if (list->format().style() == format.style()) matching = list;
            break;
          }
        }
        if (matching) matching->add(cursor.block());
        else cursor.createList(format);
      } else if (QTextList* list = cursor.currentList()) {
        list->remove(cursor.block());
        block.setIndent(0);
        block.setObjectIndex(-1);
        cursor.setBlockFormat(block);
      }
    }
    QTextCharFormat format;
    format.setFontWeight(span.bold ? QFont::Bold : QFont::Normal);
    format.setFontItalic(span.italic); format.setFontUnderline(span.underline);
    format.setFontOverline(span.overline); format.setFontStrikeOut(span.strike);
    if (span.superscript) format.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
    if (span.subscript) format.setVerticalAlignment(QTextCharFormat::AlignSubScript);
    if (span.hasColor || !inheritColor) format.setForeground(span.hasColor ? QColor::fromRgb(span.color) : color);
    if (!span.font.empty()) format.setFontFamilies({QString::fromUtf8(span.font.c_str())});
    // Caps is a display attribute: keep the typed casing so an edited document round-trips it.
    if (span.caps) format.setFontCapitalization(QFont::AllUppercase);
    if (span.heightFactor != 1.f) {
      format.setProperty(kHeightFactor, span.heightFactor);
      if (basePx > 0) format.setProperty(QTextFormat::FontPixelSize, std::max(1, qRound(basePx * span.heightFactor)));
    }
    if (span.widthFactor != 1.f) {
      format.setProperty(kWidthFactor, span.widthFactor);
      format.setFontStretch(std::clamp(qRound(span.widthFactor * 100.f), 1, 4000));
    }
    if (span.tracking != 1.f) {
      format.setProperty(kTracking, span.tracking);
      format.setFontLetterSpacingType(QFont::PercentageSpacing);
      format.setFontLetterSpacing(span.tracking * 100.0);
    }
    if (span.obliqueDeg != 0.f) format.setProperty(kOblique, span.obliqueDeg);
    if (span.stack) format.setProperty(kStack, true);
    const std::string text = wire.substr(span.rawBegin, span.rawEnd - span.rawBegin);
    cursor.insertText(QString::fromUtf8(text.c_str()), format);
    paragraphStart = !text.empty() && text.back() == 0x0A;
  }
}

void QtRescaleRuns(QTextDocument& document) {
  const int basePx = document.defaultFont().pixelSize();
  if (basePx <= 0) return;
  QTextCursor cursor(&document);
  for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment fragment = it.fragment();
      if (!fragment.charFormat().hasProperty(kHeightFactor)) continue;
      QTextCharFormat format;
      format.setProperty(QTextFormat::FontPixelSize,
                         std::max(1, qRound(basePx * fragment.charFormat().doubleProperty(kHeightFactor))));
      cursor.setPosition(fragment.position());
      cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
      cursor.mergeCharFormat(format);
    }
}

void QtSetRunFactor(QTextCharFormat& format, int which, double value, int basePx) {
  const int property = which == 'h' ? kHeightFactor : which == 'q' ? kOblique : which == 't' ? kTracking : kWidthFactor;
  const double neutral = which == 'q' ? 0.0 : 1.0;
  if (value == neutral) format.clearProperty(property);
  else format.setProperty(property, value);
  if (which == 'h') {
    if (value == neutral || basePx <= 0) format.clearProperty(QTextFormat::FontPixelSize);
    else format.setProperty(QTextFormat::FontPixelSize, std::max(1, qRound(basePx * value)));
  } else if (which == 't') {
    format.setFontLetterSpacingType(QFont::PercentageSpacing);
    format.setFontLetterSpacing(value * 100.0);
  } else if (which == 'w') {
    format.setFontStretch(std::clamp(qRound(value * 100.0), 1, 4000));
  }
}

void QtSetRunStack(QTextCharFormat& format, bool on) {
  if (on) format.setProperty(kStack, true);
  else format.clearProperty(kStack);
}

bool QtRunStacked(const QTextCharFormat& format) { return format.boolProperty(kStack); }

bool QtBlockDistributed(const QTextBlockFormat& format) { return format.boolProperty(kDistribute); }

double QtRunFactor(const QTextCharFormat& format, int which) {
  const int property = which == 'h' ? kHeightFactor : which == 'q' ? kOblique : which == 't' ? kTracking : kWidthFactor;
  return format.hasProperty(property) ? format.doubleProperty(property) : which == 'q' ? 0.0 : 1.0;
}

void QtSetBlockStyle(QTextCursor& cursor, char align, const std::string& list) {
  QTextBlockFormat block = cursor.blockFormat();
  block.clearProperty(kDistribute);
  switch (align) {
    case 'l': block.setAlignment(Qt::AlignLeft); break;
    case 'c': block.setAlignment(Qt::AlignHCenter); break;
    case 'r': block.setAlignment(Qt::AlignRight); break;
    case 'j': block.setAlignment(Qt::AlignJustify); break;
    case 'd': block.setAlignment(Qt::AlignJustify); block.setProperty(kDistribute, true); break;
    case 0: block.clearProperty(QTextFormat::BlockAlignment); break;
    default: break;
  }
  if (align != '-') cursor.setBlockFormat(block);
  if (list == "-") return;  // the list is left as it is
  QTextList* current = cursor.currentList();
  if (list.empty()) {
    if (current) {
      for (QTextBlock b = cursor.document()->findBlock(cursor.selectionStart());
           b.isValid() && b.position() <= cursor.selectionEnd(); b = b.next())
        if (b.textList()) b.textList()->remove(b);
      QTextBlockFormat plain = cursor.blockFormat();
      plain.setIndent(0);
      cursor.setBlockFormat(plain);
    }
    return;
  }
  if (current) {
    QTextListFormat format = current->format();
    format.setStyle(ListStyle(list));
    current->setFormat(format);
  } else {
    cursor.createList(ListStyle(list));
  }
}

void MeasureQtText(float pixels, const std::string& wire, const std::string& family, float* width, float* height) {
  QTextDocument document;
  PopulateQtText(document, pixels, wire, family);
  document.adjustSize();
  if (width) *width = static_cast<float>(document.idealWidth());
  if (height) *height = static_cast<float>(document.size().height());
}

std::string QtTextToMtextWire(const QTextDocument& document) {
  std::string wire;
  for (auto block = document.begin(); block.isValid(); block = block.next()) {
    if (block != document.begin()) wire += '\n';
    const QTextBlockFormat blockFormat = block.blockFormat();
    if (blockFormat.hasProperty(QTextFormat::BlockAlignment)) {
      const Qt::Alignment align = blockFormat.alignment() & Qt::AlignHorizontal_Mask;
      const char* code = blockFormat.boolProperty(kDistribute) ? "d"
          : align & Qt::AlignHCenter ? "c" : align & Qt::AlignRight ? "r" : align & Qt::AlignJustify ? "j" : "l";
      wire += std::string("[[pa:") + code + "]]";
    }
    if (const QTextList* list = block.textList())
      wire += std::string("[[li:") + ListName(list->format().style()) + ":" +
              std::to_string(std::max(0, list->format().indent() - 1)) + "]]";
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const auto fragment = it.fragment();
      if (!fragment.isValid()) continue;
      const auto format = fragment.charFormat();
      std::string open, close;
      const auto wrap = [&](const std::string& a, const std::string& b) { open += a; close = b + close; };
      if (format.hasProperty(kHeightFactor)) wrap("[[h:" + Number(format.doubleProperty(kHeightFactor)) + "]]", "[[/h]]");
      if (format.hasProperty(kWidthFactor)) wrap("[[w:" + Number(format.doubleProperty(kWidthFactor)) + "]]", "[[/w]]");
      if (format.hasProperty(kOblique)) wrap("[[q:" + Number(format.doubleProperty(kOblique)) + "]]", "[[/q]]");
      if (format.hasProperty(kTracking)) wrap("[[t:" + Number(format.doubleProperty(kTracking)) + "]]", "[[/t]]");
      if (format.fontWeight() >= QFont::Bold) wrap("[[b]]", "[[/b]]");
      if (format.fontItalic()) wrap("[[i]]", "[[/i]]");
      if (format.fontUnderline()) wrap("[[u]]", "[[/u]]");
      if (format.fontOverline()) wrap("[[o]]", "[[/o]]");
      if (format.fontStrikeOut()) wrap("[[s]]", "[[/s]]");
      if (format.verticalAlignment() == QTextCharFormat::AlignSuperScript) wrap("[[sup]]", "[[/sup]]");
      if (format.verticalAlignment() == QTextCharFormat::AlignSubScript) wrap("[[sub]]", "[[/sub]]");
      if (format.boolProperty(kStack)) wrap("[[stack]]", "[[/stack]]");
      if (format.fontCapitalization() == QFont::AllUppercase) wrap("[[caps]]", "[[/caps]]");
      if (format.hasProperty(QTextFormat::FontFamilies)) {
        const auto families = format.fontFamilies().toStringList();
        if (!families.isEmpty()) wrap("[[font:" + families.front().toUtf8().toStdString() + "]]", "[[/font]]");
      }
      if (format.foreground().style() != Qt::NoBrush) {
        const auto rgb = format.foreground().color().name(QColor::HexRgb).mid(1).toUpper();
        wrap("[[color:" + rgb.toStdString() + "]]", "[[/color]]");
      }
      wire += open + fragment.text().toUtf8().toStdString() + close;
    }
  }
  return wire;
}

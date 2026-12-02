#pragma once
#include <QColor>
#include <QString>
#include <string>
class QFont;
class QTextDocument;
class QTextCharFormat;
class QTextBlockFormat;
class QTextCursor;
QString QtFontFamilyForCadFont(const std::string& fontName);
// The font whose capitals are \p pixels high: CAD's text height, not the font's em size.
QFont QtCapHeightFont(const std::string& family, float pixels);
// The requested pixel height is CAD's nominal character/cap height, not the font's em size.
void PopulateQtText(QTextDocument& document, float pixels, const std::string& wire,
                    const std::string& family, const QColor& color = Qt::white, bool inheritColor = false);
void MeasureQtText(float pixels, const std::string& wire, const std::string& family,
                   float* width, float* height);

// Serialize supported character formatting back to the drawing's MTEXT wire.
std::string QtTextToMtextWire(const QTextDocument& document);

// Issue #1624: runs sized as a factor of the text height follow the document's default font when it changes.
void QtRescaleRuns(QTextDocument& document);
// Set or read a run's height ('h'), oblique ('q'), tracking ('t') or width ('w') factor; a neutral value clears it.
void QtSetRunFactor(QTextCharFormat& format, int which, double value, int basePx);
double QtRunFactor(const QTextCharFormat& format, int which);
// A run drawn as a stacked fraction; a paragraph spread to both edges, last line included.
void QtSetRunStack(QTextCharFormat& format, bool on);
bool QtRunStacked(const QTextCharFormat& format);
bool QtBlockDistributed(const QTextBlockFormat& format);
// The paragraphs under \p cursor: \p align one of l c r j d, 0 for the object's, '-' to leave it; \p list one of
// bullet number lower upper, empty for none, "-" to leave it.
void QtSetBlockStyle(QTextCursor& cursor, char align, const std::string& list);

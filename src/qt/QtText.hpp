#pragma once
#include <QColor>
#include <QString>
#include <string>
class QFont;
class QTextDocument;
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

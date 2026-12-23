#pragma once
#include <QDoubleSpinBox>
#include <QLocale>

/// A number box whose value feeds survey math. QDoubleSpinBox rounds the value itself to its decimals,
/// so this one keeps 8 and hides the trailing zeros past the third.
class FullPrecisionSpinBox : public QDoubleSpinBox {
 public:
  explicit FullPrecisionSpinBox(QWidget* parent = nullptr) : QDoubleSpinBox(parent) { setDecimals(8); }

  QString textFromValue(double value) const override {
    QString text = QDoubleSpinBox::textFromValue(value);
    const qsizetype point = text.lastIndexOf(locale().decimalPoint());
    if (point < 0) return text;
    while (text.size() > point + 4 && text.endsWith(locale().zeroDigit())) text.chop(1);
    return text;
  }
};

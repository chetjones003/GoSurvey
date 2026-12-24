#pragma once
#include <QDoubleSpinBox>
#include <QLocale>

/// A number box whose value feeds survey math. QDoubleSpinBox rounds the value itself to its decimals,
/// so this one keeps 8 and shows only the digits the value has, never fewer than three decimals.
class FullPrecisionSpinBox : public QDoubleSpinBox {
 public:
  explicit FullPrecisionSpinBox(QWidget* parent = nullptr) : QDoubleSpinBox(parent) { setDecimals(8); }

  QString textFromValue(double value) const override {
    const QLocale shown = locale();
    QString text = shown.toString(value, 'f', QLocale::FloatingPointShortest);
    if (!isGroupSeparatorShown()) text.remove(shown.groupSeparator());
    const qsizetype point = text.lastIndexOf(shown.decimalPoint());
    if (point < 0 || text.size() < point + 4) {
      text = shown.toString(value, 'f', 3);
      if (!isGroupSeparatorShown()) text.remove(shown.groupSeparator());
    }
    return text;
  }
};

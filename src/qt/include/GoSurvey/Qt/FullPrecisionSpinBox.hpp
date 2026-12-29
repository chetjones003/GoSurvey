#pragma once
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QLocale>

#include <algorithm>

/// A number box whose value feeds survey math. QDoubleSpinBox rounds the value itself to its decimals,
/// so this one keeps 12 and shows only the digits the value has, never fewer than three decimals.
class FullPrecisionSpinBox : public QDoubleSpinBox {
 public:
  explicit FullPrecisionSpinBox(QWidget* parent = nullptr) : QDoubleSpinBox(parent) { setDecimals(12); }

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

/// Shows \p stored in \p box as a number the user has not edited. From then on the box remembers whether it was
/// edited, typing the very number it already shows included.
inline void FillBox(QDoubleSpinBox& box, double stored) {
  static constexpr char kEdited[] = "edited";
  if (!box.property(kEdited).isValid()) {
    const auto edited = [&box] { box.setProperty(kEdited, true); };
    QObject::connect(&box, &QDoubleSpinBox::valueChanged, &box, edited);
    if (auto* text = box.findChild<QLineEdit*>()) QObject::connect(text, &QLineEdit::textEdited, &box, edited);
  }
  box.setValue(stored);
  box.setProperty(kEdited, false);
}

/// What OK stores for a box given \p stored by FillBox: that very number, unless the box was edited. A QDoubleSpinBox
/// rounds what it is given to its decimals and holds it to its range, so storing its value would change a number nobody
/// touched (issue #1908).
inline double UneditedOr(double stored, const QDoubleSpinBox& box) {
  const double shown = std::clamp(QString::number(stored, 'f', box.decimals()).toDouble(), box.minimum(), box.maximum());
  return !box.property("edited").toBool() && box.value() == shown ? stored : box.value();
}

/// \p value for a text field that is read back: every digit it has, and never fewer than \p atLeast decimals.
inline QString ExactText(double value, int atLeast = 0) {
  const QString text = QString::number(value, 'f', QLocale::FloatingPointShortest);
  const qsizetype point = text.indexOf('.');
  return (point < 0 ? 0 : text.size() - point - 1) < atLeast ? QString::number(value, 'f', atLeast) : text;
}

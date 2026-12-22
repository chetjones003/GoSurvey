#pragma once
#include <QComboBox>
#include <QFontMetrics>
#include <QStyle>
#include <QStyleOptionComboBox>

/// A drop-down that ends a value too long for its field with "...". QComboBox cuts it mid-letter.
class ElidedComboBox : public QComboBox {
 public:
  using QComboBox::QComboBox;

 protected:
  void initStyleOption(QStyleOptionComboBox* option) const override {
    QComboBox::initStyleOption(option);
    int width = style()->subControlRect(QStyle::CC_ComboBox, option, QStyle::SC_ComboBoxEditField, this).width();
    if (!option->currentIcon.isNull()) width -= option->iconSize.width() + 4;
    option->currentText = option->fontMetrics.elidedText(option->currentText, Qt::ElideRight, width - 2);
  }
};

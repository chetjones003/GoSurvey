#pragma once

#include <QFileDialog>

class QtFilePicker : public QFileDialog {
public:
  enum class SaveSuffix { IfMissing, Required };

  QtFilePicker(QWidget* parent, const QString& title, const QString& initial = {},
               const QString& filter = {}, FileMode mode = ExistingFile, AcceptMode accept = AcceptOpen);

  static QString getOpenFileName(QWidget* parent, const QString& title,
                                 const QString& initial = {}, const QString& filter = {});
  static QStringList getOpenFileNames(QWidget* parent, const QString& title,
                                      const QString& initial = {}, const QString& filter = {});
  static QString getSaveFileName(QWidget* parent, const QString& title, const QString& initial = {},
                                 const QString& filter = {}, QString* selectedFilter = nullptr,
                                 SaveSuffix suffix = SaveSuffix::IfMissing);
  static QString getExistingDirectory(QWidget* parent, const QString& title, const QString& initial = {});
  static void RememberOpenFile(const QString& title, const QString& filter, const QString& path);
};

#pragma once

#include <QFileDialog>

class QtFilePicker : public QFileDialog {
public:
  QtFilePicker(QWidget* parent, const QString& title, const QString& initial = {},
               const QString& filter = {}, FileMode mode = ExistingFile, AcceptMode accept = AcceptOpen);

  static QString getOpenFileName(QWidget* parent, const QString& title,
                                 const QString& initial = {}, const QString& filter = {});
  static QStringList getOpenFileNames(QWidget* parent, const QString& title,
                                      const QString& initial = {}, const QString& filter = {});
  static QString getSaveFileName(QWidget* parent, const QString& title, const QString& initial = {},
                                 const QString& filter = {}, QString* selectedFilter = nullptr);
  static QString getExistingDirectory(QWidget* parent, const QString& title, const QString& initial = {});
  static void RememberOpenFile(const QString& title, const QString& filter, const QString& path);
};

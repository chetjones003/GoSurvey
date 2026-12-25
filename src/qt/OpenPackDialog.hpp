#pragma once
// The form for a project someone sent (#1931): what the file holds and where the project goes. A plain view, like
// ShareProjectDialog: EditorWindow does the work in OpenPackActions.

#include "ProjectFormParts.hpp"

#include <QDialog>
#include <QString>

#include <functional>

class QTimer;

struct OpenPackActions {
  struct Pack {
    QString problem;  ///< why it cannot be opened; empty when it can
    QString project;  ///< its name, to call the folder by
    QString about;    ///< "Packed 24 Dec 2026  ·  12 files  ·  18.2 MB"
    QString leftOut;  ///< what the sender left out; may be empty
  };
  std::function<Pack(const QString& path)> read;
  std::function<QString(const QString& folder, const QString& project)> suggestedName;
  struct Place {
    QString nameProblem, folderProblem, note;
  };
  std::function<Place(const QString& folder, const QString& name)> checkPlace;
  /// Returns why it could not be opened, or empty.
  std::function<QString(const QString& pack, const QString& folder, const QString& name, const std::function<void(const QString&)>& progress)> open;
};

class OpenPackDialog final : public QDialog {
 public:
  OpenPackDialog(const QString& pack, const QString& folder, OpenPackActions actions, QWidget* parent);
  void done(int result) override;

 private:
  void Read();
  void SuggestName();  ///< until the user names the folder
  void Validate();
  void Open();
  QString Folder() const;
  QString File() const;

  OpenPackActions m_Actions;
  projectform::Shell m_Shell;
  OpenPackActions::Pack m_Pack;
  QLineEdit *m_File = nullptr, *m_Name = nullptr, *m_Folder = nullptr;
  QLabel *m_FileHint = nullptr, *m_LeftOut = nullptr, *m_NameHint = nullptr, *m_FolderHint = nullptr;
  QTimer *m_ReadSoon = nullptr, *m_CheckSoon = nullptr;
  bool m_NameTouched = false;
  bool m_Working = false;
};

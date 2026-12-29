#pragma once
// The Share form (#1931): what a coworker gets, what to do about files that would be left behind, and then where
// the file is. A plain view, like TurnoverDialog: EditorWindow does the work in ShareActions.

#include "ProjectFormParts.hpp"

#include <QDialog>
#include <QString>

#include <array>
#include <functional>
#include <vector>

class QCheckBox;
class QTimer;

struct ShareOptions {
  QString project;
  QString folder;
};

/// The things the user may put in or leave out.
enum class ShareChoice { Links, Clouds, Turnovers };
inline constexpr std::size_t kShareChoices = 3;

struct ShareContents {
  struct Choice {
    bool offered = false, on = false, available = true;
    QString label, note, tip;
  };
  /// Something the coworker would miss, that can be put right here.
  struct Problem {
    int id = 0;
    QString text, note, tip, fix;
  };
  QString summary;  ///< "3 drawings, 1,284 points and 5 PDFs"
  QString size;     ///< "About 18.2 MB before it is compressed"
  bool large = false;
  std::array<Choice, kShareChoices> choices;
  std::vector<Problem> problems;
  QString error;  ///< why nothing can be shared; empty when it can
};

struct ShareActions {
  std::function<ShareContents()> contents;
  std::function<void(ShareChoice choice, bool on)> choose;
  std::function<QString(int problem)> fix;  ///< why it could not be fixed, or empty
  struct Place {
    QString nameProblem, folderProblem, note;
    bool replaces = false;
  };
  std::function<QString(const QString& folder)> suggestedName;
  std::function<Place(const QString& folder, const QString& name)> checkPlace;
  struct Made {
    QString path, summary;
    QStringList lines;
  };
  /// Returns why it could not be made, or empty with \p made filled in.
  std::function<QString(const QString& folder, const QString& name, const std::function<void(const QString&)>& progress, Made* made)> create;
  std::function<void(const QString& path)> showInFolder;
};

class ShareProjectDialog final : public QDialog {
 public:
  ShareProjectDialog(ShareOptions options, ShareActions actions, QWidget* parent);
  void done(int result) override;

 private:
  void ShowContents();
  void Validate();
  void Create();
  void Later(std::function<void()> change);  ///< once the click that asked for it is finished
  QString Folder() const;

  ShareOptions m_Options;
  ShareActions m_Actions;
  projectform::Shell m_Shell;
  QLabel *m_Summary = nullptr, *m_Size = nullptr, *m_NameHint = nullptr, *m_FolderHint = nullptr;
  std::array<QCheckBox*, kShareChoices> m_Choices{};
  std::array<QLabel*, kShareChoices> m_ChoiceNotes{};
  QFrame* m_ProblemCard = nullptr;
  QVBoxLayout* m_Problems = nullptr;
  QLineEdit *m_Name = nullptr, *m_Folder = nullptr;
  QTimer* m_Check = nullptr;
  QString m_Error, m_FixError;
  bool m_NameTouched = false;
  bool m_Working = false;
  bool m_Made = false;
};

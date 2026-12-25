#pragma once
// The New Project form (#1931): one page for a project's name, details, place, settings and the files to bring in.
// A plain view, like ProjectHomePage: EditorWindow fills NewProjectOptions and does the work in NewProjectActions,
// so nothing here knows about project files, coordinate systems or commands.

#include <QDialog>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QCompleter;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
class QTimer;
class QVBoxLayout;

/// A coordinate system as the user picks it. Empty code: none.
struct NewProjectSystem {
  QString code;
  QString label;
  int unit = -1;  ///< the unit it is in, as an index into NewProjectOptions::units, or -1
};

struct NewProjectForm {
  QString name, jobNumber, client, location;
  QString folder;  ///< the folder the project's own folder goes in
  int source = 0;  ///< index into NewProjectOptions::sources
  QString systemCode;
  int unit = 0;
};

struct NewProjectOptions {
  struct Source {
    QString label;
    NewProjectSystem system;
    int unit = 0;
  };
  std::vector<Source> sources;  ///< settings to start from; the first is chosen
  QStringList units, clients, locations, pointOrders;
  NewProjectForm start;
  QStringList files;  ///< to bring in from the start
};

/// One file in the list, after a check against the settings on the form.
struct NewProjectRow {
  enum class Tone { Good, Warning, Error };
  QString name, path, note;
  Tone tone = Tone::Good;
  bool include = true;
  int pointOrder = -1;  ///< a point file's column order, or -1
  QString firstPoint;   ///< how its first row reads in that order
};

struct NewProjectActions {
  struct PlaceCheck {
    QString nameProblem, folderProblem;  ///< at most one, shown beside its field; both empty when the project can go there
    QString hint;                        ///< anything else worth saying
  };
  std::function<PlaceCheck(const QString& folder, const QString& name)> checkPlace;
  std::function<std::vector<NewProjectSystem>(const QString& search)> findSystems;
  /// Reads a file and adds it to the list. False when it is listed already. \p system and \p unit get what a
  /// drawing was drawn in.
  std::function<bool(const QString& path, NewProjectSystem* system, int* unit)> addFile;
  std::function<void(int row, bool include)> includeFile;
  std::function<void(int row, int order)> setPointOrder;
  std::function<std::vector<NewProjectRow>(const NewProjectForm&)> checkFiles;
  /// Creates the project. Returns why it could not, or empty.
  std::function<QString(const NewProjectForm&, const std::function<void(const QString& file)>& progress)> create;
};

class NewProjectDialog final : public QDialog {
 public:
  NewProjectDialog(NewProjectOptions options, NewProjectActions actions, QWidget* parent);
  void done(int result) override;

 protected:
  void changeEvent(QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  NewProjectForm Form() const;
  void AddFiles(const QStringList& paths);
  void ReadNextFile();
  void SetSystem(const NewProjectSystem& system, const QString& from);
  void SearchSystems(const QString& text);
  void SettingsChanged();  ///< the coordinate system or units: check the files again
  void ShowFiles();
  void Validate();
  void Create();
  void MarkDrop(bool over);

  NewProjectOptions m_Options;
  NewProjectActions m_Actions;
  QWidget* m_Body = nullptr;
  QLineEdit *m_Name = nullptr, *m_Job = nullptr, *m_Client = nullptr, *m_Location = nullptr, *m_Folder = nullptr, *m_System = nullptr;
  QComboBox *m_Source = nullptr, *m_Unit = nullptr;
  QLabel *m_NameProblem = nullptr, *m_FolderHint = nullptr, *m_SystemHint = nullptr, *m_UnitHint = nullptr, *m_Status = nullptr;
  QFrame* m_Drop = nullptr;
  QVBoxLayout* m_FileRows = nullptr;
  QWidget* m_FileList = nullptr;
  QPushButton* m_Create = nullptr;
  QTimer* m_FolderCheck = nullptr;
  QStandardItemModel* m_SystemChoices = nullptr;
  QCompleter* m_SystemPopup = nullptr;
  NewProjectSystem m_Chosen;
  bool m_SettingsChosen = false;  ///< the user or a drawing settled the system, so another drawing's no longer replaces it
  bool m_UnitFromFile = false;
  bool m_NameTouched = false;
  bool m_Working = false;
  QString m_PlaceProblem, m_FileProblem;
  QStringList m_Reading;  ///< files still to be read
};

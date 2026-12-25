#pragma once
// The project Home page (#1931): what a project opens to. It shows the project's drawings, what needs
// attention, its shared survey points, files and turnovers. A plain view: EditorWindow fills
// ProjectHomeModel and handles the callbacks, so nothing here knows about project files or commands.

#include <QImage>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

struct ProjectHomeModel {
  struct Drawing {
    QString name;
    QString path;    ///< absolute; empty for a new drawing that has never been saved
    QString status;  ///< "Open · unsaved changes", "Saved yesterday"
    QImage picture;  ///< null shows a placeholder
    int tab = 0;     ///< its open drawing tab, or 0
  };
  struct Problem {
    enum class Kind { Unsaved, Linked, Missing, Untracked, Notice };  ///< Notice has no fix here
    Kind kind = Kind::Missing;
    QString text;
    QString tip;
    QString id;   ///< the tracked path (Missing)
    int tab = 0;  ///< the drawing tab (Unsaved)
  };
  struct Turnover {
    enum class State { Checking, Current, Changed };
    QString recipient;
    QString detail;  ///< "12 Dec 2026 · 4 files"
    State state = State::Checking;
    QStringList differences;  ///< the files that changed or are gone
    QString package;          ///< the file that was handed over, when it is still there
  };
  struct FileCount {
    QString label;
    QStringList paths;  ///< absolute
  };

  QString name;
  QString detail;  ///< coordinate system and units
  bool hasCoordinateSystem = false;
  QString folder;
  bool readOnly = false;
  bool pointsAvailable = true;
  int pointCount = 0;
  std::vector<Drawing> drawings;
  std::vector<Problem> problems;
  std::vector<Turnover> turnovers;
  std::vector<FileCount> files;
};

struct ProjectHomeActions {
  std::function<void()> settings, share, turnover, newDrawing, addDrawing, openPoints, importPoints, addPdf, openFolder;
  std::function<void(const ProjectHomeModel::Drawing&)> openDrawing;
  std::function<void(const QString& path)> showInFolder, openFile;
  std::function<void(const ProjectHomeModel::Problem&)> fix;
  std::function<void(const ProjectHomeModel::Problem&)> forget;  ///< take a missing file off the list
};

class ProjectHomePage final : public QWidget {
 public:
  explicit ProjectHomePage(ProjectHomeActions actions, QWidget* parent = nullptr);
  /// Shows \p model. Does nothing when it is what the page already shows.
  void SetModel(const ProjectHomeModel& model);

 private:
  void Rebuild(const ProjectHomeModel& model);
  ProjectHomeActions m_Actions;
  QVBoxLayout* m_Body = nullptr;
  QWidget* m_Content = nullptr;
  QString m_Shown;  ///< fingerprint of the model on screen
  ProjectHomeModel m_Model;
  bool m_AllProblems = false;  ///< the long lists were opened with "Show all"
  bool m_AllTurnovers = false;
};

/// A drawing's picture, cropped to its linework, for a card (EditorStartPage.cpp). Null shows a placeholder.
QWidget* MakeDrawingPreview(const QImage& picture, QWidget* parent);

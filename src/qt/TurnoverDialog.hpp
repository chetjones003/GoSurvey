#pragma once
// The Create Turnover form (#1931, #1883): who it is for, what goes in, and then where the package is. A plain
// view, like NewProjectDialog: EditorWindow fills TurnoverOptions and does the work in TurnoverActions.

#include <QDialog>
#include <QImage>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

/// Whose work it is, for the contents page. Both may be left out.
struct TurnoverSender {
  QString name;
  QImage logo;
};

struct TurnoverOptions {
  QString project;
  QStringList recipients;  ///< to offer while typing
  QString recipient;
  TurnoverSender sender;  ///< as last time
  QStringList pointOrders;
};

/// One line of what can go in.
struct TurnoverLine {
  enum class Group { Sheets, Drawings, Points, Files };
  enum class Tone { Quiet, Warning, Error };
  int id = 0;  ///< what the actions below are told; stays the same when other lines come and go
  Group group = Group::Files;
  QString name, tip, note;
  Tone tone = Tone::Quiet;
  bool include = false;
  bool available = true;
  bool unsaved = false;    ///< offers to save the drawing
  bool points = false;     ///< offers the column order
  int pointOrder = 0;
  QStringList sheets;      ///< more than one: offers which
  std::vector<char> sheetOn;
};

struct TurnoverPackages {
  QStringList names;
  int current = 0;
};

/// What was made, for the last page.
struct TurnoverMade {
  QString path;
  QString summary;
  QStringList files;
};

struct TurnoverActions {
  std::function<std::vector<TurnoverLine>()> lines;
  std::function<QStringList()> remarks;  ///< things that cannot go in, said once each
  std::function<void(int id, bool on)> include;
  std::function<void(int id, int sheet, bool on)> includeSheet;
  std::function<void(int id)> save;
  std::function<void(const QStringList& paths)> addFiles;
  std::function<void(const QString& recipient)> setRecipient;  ///< may pick what this recipient got before
  std::function<TurnoverPackages()> packages;
  std::function<void(int package)> pickPackage;
  std::function<void(int order)> pickPointOrder;
  std::function<QString()> suggestedName;  ///< for this recipient, until the user names the file
  /// Looks for the sheets of the next drawing not read yet. \p name is empty when there was none left.
  std::function<QString()> nextToRead;
  std::function<void()> readNext;
  std::function<QString(const QString& fileName)> nameProblem;
  /// Returns why it could not be made, or empty with \p made filled in.
  std::function<QString(const QString& recipient, const QString& fileName, const TurnoverSender& sender,
                        const std::function<void(const QString&)>& progress, TurnoverMade* made)> create;
  std::function<void(const QString& path)> showInFolder;
};

class TurnoverDialog final : public QDialog {
 public:
  TurnoverDialog(TurnoverOptions options, TurnoverActions actions, QWidget* parent);
  void done(int result) override;

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  void ShowLines();
  void ShowPackages();
  void PickLogo();
  void ShowLogo();
  void ReadNext();
  void Validate();
  void Create();
  void ShowMade(const TurnoverMade& made);
  void MarkDrop(bool over);
  void Later(std::function<void()> change);  ///< once the click that asked for it is finished

  TurnoverOptions m_Options;
  TurnoverActions m_Actions;
  QStackedWidget* m_Pages = nullptr;
  QScrollArea* m_Scroll = nullptr;
  QWidget* m_Body = nullptr;
  QWidget* m_List = nullptr;
  QVBoxLayout* m_Lines = nullptr;
  QLineEdit *m_Recipient = nullptr, *m_FileName = nullptr, *m_Sender = nullptr;
  QToolButton* m_Logo = nullptr;
  QComboBox* m_Package = nullptr;
  QLabel *m_RecipientHint = nullptr, *m_NameHint = nullptr, *m_SenderHint = nullptr, *m_Status = nullptr;
  QFrame* m_Drop = nullptr;
  QPushButton *m_Create = nullptr, *m_Cancel = nullptr;
  int m_Chosen = 0;
  bool m_RecipientTouched = false;
  bool m_NameTouched = false;
  bool m_Working = false;
  bool m_Made = false;
};

#include "OpenPackDialog.hpp"

#include <QApplication>
#include <QDir>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

using namespace projectform;

OpenPackDialog::OpenPackDialog(const QString& pack, const QString& folder, OpenPackActions actions, QWidget* parent)
    : QDialog(parent), m_Actions(std::move(actions)) {
  setObjectName("openPackDialog");
  setWindowTitle("Open a project you were sent");
  setWindowModality(Qt::WindowModal);
  setMinimumSize(480, 300);
  m_Shell = BuildShell(this);
  auto* body = m_Shell.body;
  auto* page = m_Shell.page;
  page->addWidget(Text("The project becomes a folder of its own on this computer. The file you were sent stays as it is.",
                       "projectFormSummary", "secondary", body));
  const auto field = [body](const char* objectName, const QString& value, const QString& placeholder) {
    auto* edit = new QLineEdit(value, body);
    edit->setObjectName(objectName);
    edit->setPlaceholderText(placeholder);
    return edit;
  };
  const auto browse = [body](const char* objectName, const QString& spoken) {
    auto* button = new QPushButton(QString::fromUtf8("Browse…"), body);
    button->setObjectName(objectName);
    button->setAccessibleName(spoken);
    button->setAutoDefault(false);
    return button;
  };
  auto* what = Card(body);
  auto* grid = FieldGrid(what);
  grid->setColumnStretch(1, 1);
  m_File = field("openPackFile", QDir::toNativeSeparators(pack), "The .gspack file you were sent");
  auto* findFile = browse("openPackBrowseFile", "Choose the file you were sent");
  m_FileHint = Hint(what);
  m_LeftOut = Hint(what);
  grid->addWidget(Caption("File", m_File, what), 0, 0);
  grid->addWidget(m_File, 0, 1);
  grid->addWidget(findFile, 0, 2);
  grid->addWidget(m_FileHint, 1, 1, 1, 2);
  grid->addWidget(m_LeftOut, 2, 1, 1, 2);
  page->addWidget(what);

  auto* where = Card(body);
  auto* place = FieldGrid(where);
  place->setColumnStretch(1, 1);
  m_Name = field("openPackName", {}, "What to call its folder");
  m_NameHint = Hint(where);
  m_Folder = field("openPackFolder", QDir::toNativeSeparators(folder), "Choose a folder");
  auto* findFolder = browse("openPackBrowseFolder", "Choose the folder to save in");
  m_FolderHint = Hint(where);
  place->addWidget(Caption("Folder name", m_Name, where), 0, 0);
  place->addWidget(m_Name, 0, 1, 1, 2);
  place->addWidget(m_NameHint, 1, 1, 1, 2);
  place->addWidget(Caption("Save in", m_Folder, where), 2, 0);
  place->addWidget(m_Folder, 2, 1);
  place->addWidget(findFolder, 2, 2);
  place->addWidget(m_FolderHint, 3, 1, 1, 2);
  page->addWidget(where);
  page->addStretch(1);
  AddFooter(this, &m_Shell, "openPack", "Open project");

  const auto soon = [this](std::function<void()> action) {
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, std::move(action));
    return timer;
  };
  m_ReadSoon = soon([this] { Read(); });
  m_CheckSoon = soon([this] { SuggestName(); Validate(); });
  connect(m_File, &QLineEdit::textEdited, this, [this] {
    m_Shell.action->setEnabled(false);
    m_ReadSoon->start();
  });
  connect(m_Name, &QLineEdit::textEdited, this, [this] {
    m_NameTouched = true;
    m_CheckSoon->start();
  });
  connect(m_Folder, &QLineEdit::textEdited, this, [this] { m_CheckSoon->start(); });
  connect(findFile, &QPushButton::clicked, this, [this] {
    const QString file = QtFilePicker::getOpenFileName(this, "Choose the file you were sent", m_File->text(), "GoSurvey project to share (*.gspack)");
    if (file.isEmpty()) return;
    m_File->setText(QDir::toNativeSeparators(file));
    Read();
  });
  connect(findFolder, &QPushButton::clicked, this, [this] {
    const QString chosen = QtFilePicker::getExistingDirectory(this, "Choose the folder to save in", m_Folder->text());
    if (chosen.isEmpty()) return;
    m_Folder->setText(QDir::toNativeSeparators(chosen));
    SuggestName();
    Validate();
  });
  connect(m_Shell.action, &QPushButton::clicked, this, &OpenPackDialog::Open);

  Read();
  SizeToPage(this, m_Shell, 600);
  (m_Pack.problem.isEmpty() ? m_Name : m_File)->setFocus();
  (m_Pack.problem.isEmpty() ? m_Name : m_File)->selectAll();
}

QString OpenPackDialog::Folder() const { return QDir::fromNativeSeparators(m_Folder->text().trimmed()); }
QString OpenPackDialog::File() const { return QDir::fromNativeSeparators(m_File->text().trimmed().remove('"')); }

void OpenPackDialog::Read() {
  if (m_Working) return;
  m_ReadSoon->stop();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  m_Pack = m_Actions.read(File());
  QApplication::restoreOverrideCursor();
  Say(m_FileHint, m_Pack.problem.isEmpty() ? m_Pack.about : m_Pack.problem, m_Pack.problem.isEmpty() ? "secondary" : "error");
  Say(m_LeftOut, m_Pack.leftOut, "warning");
  SuggestName();
  Validate();
}

void OpenPackDialog::SuggestName() {
  if (!m_NameTouched) m_Name->setText(m_Pack.project.isEmpty() ? QString() : m_Actions.suggestedName(Folder(), m_Pack.project));
}

void OpenPackDialog::Validate() {
  if (m_Working) return;
  m_CheckSoon->stop();
  if (!m_Pack.problem.isEmpty()) {
    Say(m_NameHint, {}, "secondary");
    Say(m_FolderHint, {}, "secondary");
    Say(m_Shell.status, "Choose the file you were sent to continue.", "secondary");
    m_Shell.action->setEnabled(false);
    return;
  }
  const auto place = m_Actions.checkPlace(Folder(), m_Name->text().trimmed());
  Say(m_NameHint, place.nameProblem, "error");
  Say(m_FolderHint, place.folderProblem.isEmpty() ? place.note : place.folderProblem, place.folderProblem.isEmpty() ? "secondary" : "error");
  const QString why = !place.nameProblem.isEmpty() ? QString("Change the folder name to continue.")
                      : !place.folderProblem.isEmpty() ? QString("Choose another folder to continue.") : QString();
  Say(m_Shell.status, why, "secondary");
  m_Shell.action->setEnabled(why.isEmpty());
}

void OpenPackDialog::Open() {
  if (m_Working) return;
  if (m_ReadSoon->isActive()) Read();
  Validate();
  if (!m_Shell.action->isEnabled()) return;
  m_Working = true;
  QWidget* focus = focusWidget();
  m_Shell.body->setEnabled(false);
  m_Shell.action->setEnabled(false);
  m_Shell.cancel->setEnabled(false);
  m_Shell.action->setText(QString::fromUtf8("Opening…"));
  QApplication::setOverrideCursor(Qt::WaitCursor);
  Say(m_Shell.status, QString::fromUtf8("Checking the file…"), "secondary");
  const QString problem = m_Actions.open(File(), Folder(), m_Name->text().trimmed(),
      [this](const QString& name) { Say(m_Shell.status, QString::fromUtf8("Unpacking %1…").arg(name), "secondary"); });
  QApplication::restoreOverrideCursor();
  m_Working = false;
  if (problem.isEmpty()) {
    accept();
    return;
  }
  // Nothing was kept; everything typed is still here.
  m_Shell.body->setEnabled(true);
  m_Shell.cancel->setEnabled(true);
  m_Shell.action->setText("Open project");
  Validate();
  if (focus) focus->setFocus();
  Say(m_Shell.status, problem, "error");
}

void OpenPackDialog::done(int result) {
  if (m_Working) return;  // Esc or the close button while the project is being unpacked
  QDialog::done(result);
}

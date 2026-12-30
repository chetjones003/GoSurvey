#include "ShareProjectDialog.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QGuiApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QMimeData>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>

using namespace projectform;

namespace {
constexpr std::array<const char*, kShareChoices> kChoiceNames = {"shareLinks", "shareClouds", "shareTurnovers"};
}

ShareProjectDialog::ShareProjectDialog(ShareOptions options, ShareActions actions, QWidget* parent)
    : QDialog(parent), m_Options(std::move(options)), m_Actions(std::move(actions)) {
  setObjectName("shareProjectDialog");
  setWindowTitle("Share " + m_Options.project);
  setWindowModality(Qt::WindowModal);
  setMinimumSize(480, 340);
  m_Shell = BuildShell(this);
  auto* body = m_Shell.body;
  auto* page = m_Shell.page;
  page->addWidget(Text("Sends the whole working project as one file. Your coworker double-clicks it and the project opens in GoSurvey.",
                       "projectFormSummary", "secondary", body));

  auto* what = Card(body);
  auto* list = new QVBoxLayout(what);
  list->setContentsMargins(12, 10, 12, 10);
  list->setSpacing(4);
  m_Summary = Text({}, "projectFormHeading", nullptr, what);
  m_Size = Text({}, "projectFormHint", "secondary", what);
  list->addWidget(m_Summary);
  list->addWidget(m_Size);
  for (std::size_t i = 0; i < kShareChoices; ++i) {
    m_Choices[i] = new QCheckBox(what);
    m_Choices[i]->setObjectName(kChoiceNames[i]);
    m_ChoiceNotes[i] = Text({}, "projectFormHint", "secondary", what);
    m_ChoiceNotes[i]->setIndent(24);
    list->addWidget(m_Choices[i]);
    list->addWidget(m_ChoiceNotes[i]);
    connect(m_Choices[i], &QCheckBox::clicked, this, [this, i](bool on) {
      Later([this, i, on] { m_Actions.choose(static_cast<ShareChoice>(i), on); });
    });
  }
  page->addWidget(what);

  m_ProblemCard = Card(body);
  m_Problems = new QVBoxLayout(m_ProblemCard);
  m_Problems->setContentsMargins(12, 10, 12, 10);
  m_Problems->setSpacing(0);
  page->addWidget(m_ProblemCard);

  auto* where = Card(body);
  auto* grid = FieldGrid(where);
  grid->setColumnStretch(1, 1);
  m_Name = new QLineEdit(where);
  m_Name->setObjectName("shareFileName");
  auto* suffix = Text(".gspack", "shareSuffix", "secondary", where);
  suffix->setWordWrap(false);
  m_NameHint = Hint(where);
  m_Folder = new QLineEdit(QDir::toNativeSeparators(m_Options.folder), where);
  m_Folder->setObjectName("shareFolder");
  m_Folder->setPlaceholderText("Choose a folder");
  auto* browse = new QPushButton(QString::fromUtf8("Browse…"), where);
  browse->setObjectName("shareBrowse");
  browse->setAutoDefault(false);
  browse->setAccessibleName("Choose the folder to save in");
  m_FolderHint = Hint(where);
  grid->addWidget(Caption("File name", m_Name, where), 0, 0);
  grid->addWidget(m_Name, 0, 1);
  grid->addWidget(suffix, 0, 2);
  grid->addWidget(m_NameHint, 1, 1, 1, 2);
  grid->addWidget(Caption("Save in", m_Folder, where), 2, 0);
  grid->addWidget(m_Folder, 2, 1);
  grid->addWidget(browse, 2, 2);
  grid->addWidget(m_FolderHint, 3, 1, 1, 2);
  page->addWidget(where);
  page->addStretch(1);
  AddFooter(this, &m_Shell, "share", "Create file to send");

  m_Check = new QTimer(this);  // looking at a network folder on every key would stall the typing
  m_Check->setSingleShot(true);
  m_Check->setInterval(150);
  connect(m_Check, &QTimer::timeout, this, [this] {
    if (!m_NameTouched) m_Name->setText(m_Actions.suggestedName(Folder()));
    Validate();
  });
  connect(m_Name, &QLineEdit::textEdited, this, [this] {
    m_NameTouched = true;
    m_Check->start();
  });
  connect(m_Folder, &QLineEdit::textEdited, this, [this] { m_Check->start(); });
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString folder = QtFilePicker::getExistingDirectory(this, "Choose the folder to save in", m_Folder->text());
    if (folder.isEmpty()) return;
    m_Folder->setText(QDir::toNativeSeparators(folder));
    if (!m_NameTouched) m_Name->setText(m_Actions.suggestedName(Folder()));
    Validate();
  });
  connect(m_Shell.action, &QPushButton::clicked, this, &ShareProjectDialog::Create);

  m_Name->setText(m_Actions.suggestedName(Folder()));
  ShowContents();
  SizeToPage(this, m_Shell, 600);
  m_Name->setFocus();
  m_Name->selectAll();
}

QString ShareProjectDialog::Folder() const { return QDir::fromNativeSeparators(m_Folder->text().trimmed()); }

void ShareProjectDialog::Later(std::function<void()> change) {
  QTimer::singleShot(0, this, [this, change = std::move(change)] {
    if (m_Working || m_Made) return;
    m_FixError.clear();
    change();
    ShowContents();
  });
}

void ShareProjectDialog::ShowContents() {
  const auto contents = m_Actions.contents();
  m_Error = contents.error;
  m_Summary->setText(contents.summary);
  Say(m_Size, contents.size, contents.large ? "warning" : "secondary");
  for (std::size_t i = 0; i < kShareChoices; ++i) {
    const auto& choice = contents.choices[i];
    m_Choices[i]->setVisible(choice.offered);
    m_Choices[i]->setText(QString(choice.label).replace('&', "&&"));
    m_Choices[i]->setToolTip(choice.tip.toHtmlEscaped());
    m_Choices[i]->setChecked(choice.on);
    m_Choices[i]->setEnabled(choice.available);
    Say(m_ChoiceNotes[i], choice.offered ? choice.note : QString(), "secondary");
  }
  while (auto* item = m_Problems->takeAt(0)) {
    if (auto* old = item->widget()) {
      old->hide();
      old->deleteLater();
    }
    delete item;
  }
  m_ProblemCard->setVisible(!contents.problems.empty());
  if (!contents.problems.empty()) {
    auto* heading = Text("Before you send it", "projectFormHeading", nullptr, m_ProblemCard);
    heading->setContentsMargins(0, 0, 0, 2);
    m_Problems->addWidget(heading);
  }
  bool first = true;
  QWidget* before = m_Choices.back();  // the links are made again, so Tab is told where they sit
  for (const auto& problem : contents.problems) {
    auto* row = new QWidget(m_ProblemCard);
    row->setObjectName(std::exchange(first, false) ? "projectHomeFirstRow" : "projectHomeRow");
    row->setAttribute(Qt::WA_StyledBackground);
    auto* across = new QHBoxLayout(row);
    across->setContentsMargins(0, 4, 0, 4);
    across->setSpacing(8);
    auto* text = new QVBoxLayout;
    text->setSpacing(0);
    auto* name = new ElidedLabel(problem.text, Qt::ElideMiddle, row);
    name->setObjectName("projectFormFileName");
    if (!problem.tip.isEmpty()) name->setToolTip(problem.tip.toHtmlEscaped());
    text->addWidget(name);
    text->addWidget(Text(problem.note, "projectFormHint", "warning", row));
    across->addLayout(text, 1);
    if (!problem.fix.isEmpty()) {
      auto* fix = Link(problem.fix, problem.fix + ": " + problem.text, row);
      connect(fix, &QPushButton::clicked, this, [this, id = problem.id] { Later([this, id] { m_FixError = m_Actions.fix(id); }); });
      across->addWidget(fix);
      QWidget::setTabOrder(before, fix);
      before = fix;
    }
    m_Problems->addWidget(row);
  }
  QWidget::setTabOrder(before, m_Name);
  Validate();
}

void ShareProjectDialog::Validate() {
  if (m_Working || m_Made) return;
  const auto place = m_Actions.checkPlace(Folder(), m_Name->text().trimmed());
  Say(m_NameHint, place.nameProblem.isEmpty() ? place.note : place.nameProblem,
      !place.nameProblem.isEmpty() ? "error" : place.replaces ? "warning" : "secondary");
  Say(m_FolderHint, place.folderProblem, "error");
  const QString why = !m_Error.isEmpty() ? m_Error
                      : !place.nameProblem.isEmpty() ? QString("Change the file name to continue.")
                      : !place.folderProblem.isEmpty() ? QString("Choose another folder to continue.") : QString();
  m_Shell.action->setEnabled(why.isEmpty());
  if (!m_FixError.isEmpty()) Say(m_Shell.status, m_FixError, "error");
  else Say(m_Shell.status, why, m_Error.isEmpty() ? "secondary" : "error");
}

void ShareProjectDialog::Create() {
  if (m_Made || m_Working) return;
  m_Check->stop();
  m_FixError.clear();
  Validate();
  if (!m_Shell.action->isEnabled()) return;
  m_Working = true;
  QWidget* focus = focusWidget();
  m_Shell.body->setEnabled(false);
  m_Shell.action->setEnabled(false);
  m_Shell.cancel->setEnabled(false);
  m_Shell.action->setText(QString::fromUtf8("Creating…"));
  QApplication::setOverrideCursor(Qt::WaitCursor);
  Say(m_Shell.status, QString::fromUtf8("Creating the file…"), "secondary");
  ShareActions::Made made;
  const QString problem = m_Actions.create(Folder(), m_Name->text().trimmed(),
      [this](const QString& name) { Say(m_Shell.status, QString::fromUtf8("Adding %1…").arg(name), "secondary"); }, &made);
  QApplication::restoreOverrideCursor();
  m_Working = false;
  m_Shell.cancel->setEnabled(true);
  if (!problem.isEmpty()) {
    // Nothing was created; everything chosen is still here.
    m_Shell.body->setEnabled(true);
    m_Shell.action->setText("Create file to send");
    ShowContents();
    if (focus) focus->setFocus();
    Say(m_Shell.status, problem, "error");
    return;
  }
  m_Made = true;
  auto* card = ShowDone(this, m_Shell, "Ready to send", made.summary, made.path, made.lines,
                        [this, path = made.path] { m_Actions.showInFolder(path); });
  auto* copy = Link("Copy the file", "Copy the file, to paste into an email or chat", card->parentWidget());
  connect(copy, &QPushButton::clicked, this, [this, path = made.path] {
    auto* data = new QMimeData;
    data->setUrls({QUrl::fromLocalFile(path)});
    QGuiApplication::clipboard()->setMimeData(data);
    Say(m_Shell.status, "Copied. Paste it into an email or chat.", "secondary");
  });
  card->addSpacing(4);
  card->addWidget(copy, 0, Qt::AlignLeft);
}

void ShareProjectDialog::done(int result) {
  if (m_Working) return;  // Esc or the close button while the file is being written
  QDialog::done(result);
}

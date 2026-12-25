#include "NewProjectDialog.hpp"

#include "QtTheme.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

constexpr int kLabelWidth = 84;

/// One line that elides instead of widening the form; the whole text is its tooltip.
class ElidedLabel final : public QLabel {
 public:
  ElidedLabel(const QString& text, Qt::TextElideMode mode, QWidget* parent) : QLabel(text, parent), m_Mode(mode) {
    setTextFormat(Qt::PlainText);
    setMinimumWidth(40);
    setToolTip(text);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), m_Mode, contentsRect().width()));
  }

 private:
  Qt::TextElideMode m_Mode;
};

QFrame* Card(QWidget* parent) {
  auto* card = new QFrame(parent);
  card->setProperty("card", true);
  return card;
}

QGridLayout* FieldGrid(QFrame* card) {
  auto* grid = new QGridLayout(card);
  grid->setContentsMargins(12, 10, 12, 10);
  grid->setHorizontalSpacing(8);
  grid->setVerticalSpacing(6);
  grid->setColumnMinimumWidth(0, kLabelWidth);
  return grid;
}

QLabel* Caption(const QString& text, QWidget* field, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setBuddy(field);
  field->setAccessibleName(text);
  return label;
}

/// The line under a field: what is wrong with it, or where its value came from. Takes no room while empty.
QLabel* Hint(QWidget* parent) {
  auto* label = new QLabel(parent);
  label->setObjectName("newProjectHint");
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->hide();
  return label;
}

void Say(QLabel* label, const QString& text, const char* tone) {
  QtSetTone(label, tone);
  label->setText(text);
  label->setVisible(!text.isEmpty() || label->objectName() == "newProjectStatus");  // the status holds the buttons in place
}

void OfferValues(QLineEdit* field, const QStringList& values) {
  auto* completer = new QCompleter(values, field);
  completer->setCaseSensitivity(Qt::CaseInsensitive);
  completer->setFilterMode(Qt::MatchContains);
  field->setCompleter(completer);
}

}  // namespace

NewProjectDialog::NewProjectDialog(NewProjectOptions options, NewProjectActions actions, QWidget* parent)
    : QDialog(parent), m_Options(std::move(options)), m_Actions(std::move(actions)) {
  setObjectName("newProjectDialog");
  setWindowTitle("New project");
  setWindowModality(Qt::WindowModal);
  setAcceptDrops(true);
  setMinimumSize(560, 400);
  const QSize room = parent ? parent->window()->size() - QSize(60, 40) : QSize(720, 640);
  resize(std::min(720, room.width()), std::min(640, room.height()));

  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  auto* scroll = new QScrollArea(this);
  scroll->setObjectName("newProjectScroll");
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_Body = new QWidget(scroll);
  m_Body->setObjectName("newProjectBody");
  m_Body->setProperty("wheelNeedsFocus", true);
  auto* page = new QVBoxLayout(m_Body);
  page->setContentsMargins(16, 12, 16, 8);
  page->setSpacing(8);
  scroll->setWidget(m_Body);
  outer->addWidget(scroll, 1);

  auto* lead = new QLabel("Everything in a project shares one set of survey points and one coordinate system.", m_Body);
  lead->setWordWrap(true);
  QtSetTone(lead, "secondary");
  page->addWidget(lead);

  // The job. Only the name is needed.
  const auto edit = [this](const char* objectName, const QString& value, const QString& placeholder) {
    auto* field = new QLineEdit(value, m_Body);
    field->setObjectName(objectName);
    field->setPlaceholderText(placeholder);
    field->setAcceptDrops(false);  // a file dropped on a field is one to bring in, not text
    return field;
  };
  auto* job = Card(m_Body);
  auto* jobGrid = FieldGrid(job);
  jobGrid->setColumnStretch(1, 3);
  jobGrid->setColumnStretch(3, 2);
  m_Name = edit("newProjectName", m_Options.start.name, "For example, Miller Ranch");
  m_Job = edit("newProjectJob", m_Options.start.jobNumber, "Optional");
  m_Client = edit("newProjectClient", m_Options.start.client, "Optional");
  m_Location = edit("newProjectLocation", m_Options.start.location, "Optional");
  OfferValues(m_Client, m_Options.clients);
  OfferValues(m_Location, m_Options.locations);
  m_NameProblem = Hint(job);
  jobGrid->addWidget(Caption("Name", m_Name, job), 0, 0);
  jobGrid->addWidget(m_Name, 0, 1);
  auto* number = Caption("Job number", m_Job, job);
  number->setContentsMargins(8, 0, 0, 0);
  jobGrid->addWidget(number, 0, 2);
  jobGrid->addWidget(m_Job, 0, 3);
  jobGrid->addWidget(m_NameProblem, 1, 1, 1, 3);
  jobGrid->addWidget(Caption("Client", m_Client, job), 2, 0);
  jobGrid->addWidget(m_Client, 2, 1);
  auto* place = Caption("Location", m_Location, job);
  place->setContentsMargins(8, 0, 0, 0);
  jobGrid->addWidget(place, 2, 2);
  jobGrid->addWidget(m_Location, 2, 3);
  page->addWidget(job);

  // Where it goes and what it is measured in.
  auto* setup = Card(m_Body);
  auto* setupGrid = FieldGrid(setup);
  setupGrid->setColumnStretch(1, 1);
  m_Folder = edit("newProjectFolder", QDir::toNativeSeparators(m_Options.start.folder), "Choose a folder");
  auto* browse = new QPushButton(QString::fromUtf8("Browse…"), setup);
  browse->setObjectName("newProjectBrowse");
  browse->setAccessibleName("Choose the folder to save in");
  m_FolderHint = Hint(setup);
  m_Source = new QComboBox(setup);
  m_Source->setObjectName("newProjectSource");
  for (const auto& source : m_Options.sources) m_Source->addItem(source.label);
  m_System = edit("newProjectSystem", {}, QString::fromUtf8("Type a state, zone or code, such as Texas Central"));
  m_System->setClearButtonEnabled(true);
  m_SystemHint = Hint(setup);
  m_Unit = new QComboBox(setup);
  m_Unit->setObjectName("newProjectUnit");
  m_Unit->addItems(m_Options.units);
  m_UnitHint = Hint(setup);
  setupGrid->addWidget(Caption("Save in", m_Folder, setup), 0, 0);
  setupGrid->addWidget(m_Folder, 0, 1);
  setupGrid->addWidget(browse, 0, 2);
  setupGrid->addWidget(m_FolderHint, 1, 1, 1, 2);
  setupGrid->addWidget(Caption("Settings from", m_Source, setup), 2, 0);
  setupGrid->addWidget(m_Source, 2, 1, 1, 2);
  setupGrid->addWidget(Caption("Coordinates", m_System, setup), 3, 0);
  setupGrid->addWidget(m_System, 3, 1, 1, 2);
  setupGrid->addWidget(m_SystemHint, 4, 1, 1, 2);
  setupGrid->addWidget(Caption("Units", m_Unit, setup), 5, 0);
  setupGrid->addWidget(m_Unit, 5, 1, 1, 2);
  setupGrid->addWidget(m_UnitHint, 6, 1, 1, 2);
  page->addWidget(setup);

  // Files to bring in.
  auto* files = Card(m_Body);
  auto* filesLayout = new QVBoxLayout(files);
  filesLayout->setContentsMargins(12, 10, 12, 10);
  filesLayout->setSpacing(4);
  auto* filesTitle = new QLabel("Bring in what you already have", files);
  filesTitle->setObjectName("newProjectHeading");
  filesLayout->addWidget(filesTitle);
  m_FileList = new QWidget(files);
  m_FileList->setObjectName("newProjectFiles");
  m_FileRows = new QVBoxLayout(m_FileList);
  m_FileRows->setContentsMargins(0, 0, 0, 0);
  m_FileRows->setSpacing(0);
  filesLayout->addWidget(m_FileList);
  m_Drop = new QFrame(files);
  m_Drop->setObjectName("newProjectDrop");
  auto* drop = new QHBoxLayout(m_Drop);
  drop->setContentsMargins(12, 8, 12, 8);
  drop->setSpacing(4);
  auto* dropText = new QLabel("Drop drawings, point files, PDFs or scans here, or", m_Drop);
  QtSetTone(dropText, "secondary");
  auto* add = new QPushButton("browse", m_Drop);
  add->setObjectName("projectHomeLink");
  add->setAccessibleName("Browse for files to bring in");
  add->setFlat(true);
  add->setCursor(Qt::PointingHandCursor);
  drop->addStretch(1);
  drop->addWidget(dropText);
  drop->addWidget(add);
  drop->addStretch(1);
  filesLayout->addWidget(m_Drop);
  auto* copies = new QLabel("Files are copied and points are added to the project. Your originals stay where they are.", files);
  copies->setObjectName("newProjectHint");
  QtSetTone(copies, "secondary");
  filesLayout->addWidget(copies);
  page->addWidget(files);
  page->addStretch(1);

  auto* footerFrame = new QFrame(this);
  footerFrame->setObjectName("newProjectFooter");
  auto* footer = new QHBoxLayout(footerFrame);
  footer->setContentsMargins(16, 8, 16, 10);
  footer->setSpacing(8);
  m_Status = new QLabel(footerFrame);
  m_Status->setObjectName("newProjectStatus");
  m_Status->setTextFormat(Qt::PlainText);
  m_Status->setWordWrap(true);
  auto* cancel = new QPushButton("Cancel", footerFrame);
  cancel->setObjectName("newProjectCancel");
  m_Create = new QPushButton("Create project", footerFrame);
  m_Create->setObjectName("newProjectCreate");
  m_Create->setProperty("primaryAction", true);
  m_Create->setDefault(true);
  footer->addWidget(m_Status, 1);
  footer->addWidget(cancel);
  footer->addWidget(m_Create);
  outer->addWidget(footerFrame);

  m_SystemChoices = new QStandardItemModel(this);
  m_SystemPopup = new QCompleter(m_SystemChoices, this);
  m_SystemPopup->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
  m_SystemPopup->setMaxVisibleItems(9);
  m_System->setCompleter(m_SystemPopup);
  m_FolderCheck = new QTimer(this);
  m_FolderCheck->setSingleShot(true);
  m_FolderCheck->setInterval(150);

  connect(m_Name, &QLineEdit::textEdited, this, [this] {
    m_NameTouched = true;
    m_FolderCheck->start();
    Validate();
  });
  connect(m_Folder, &QLineEdit::textEdited, this, [this] {
    m_FolderCheck->start();
    Validate();
  });
  connect(m_FolderCheck, &QTimer::timeout, this, [this] { Validate(); });
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString folder = QFileDialog::getExistingDirectory(this, "Choose the folder to save the project in", m_Folder->text());
    if (folder.isEmpty()) return;
    m_Folder->setText(QDir::toNativeSeparators(folder));
    Validate();
  });
  connect(m_Source, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const auto& source = m_Options.sources[static_cast<size_t>(index)];
    m_SettingsChosen = false;
    m_Unit->setCurrentIndex(source.unit);
    SetSystem(source.system, {});
    m_Unit->setCurrentIndex(source.unit);
    SettingsChanged();
  });
  connect(m_System, &QLineEdit::textEdited, this, &NewProjectDialog::SearchSystems);
  connect(m_SystemPopup, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& at) {
    m_SettingsChosen = true;
    NewProjectSystem system{at.data(Qt::UserRole).toString(), at.data(Qt::DisplayRole).toString(), at.data(Qt::UserRole + 1).toInt()};
    // After the completer has put its own text in the field.
    QTimer::singleShot(0, this, [this, system] { SetSystem(system, {}); SettingsChanged(); });
  });
  // Arrowing through the list puts each name in the field, so what is left there is the choice, even after Esc.
  auto* settle = new QTimer(this);
  settle->setSingleShot(true);
  settle->setInterval(300);
  connect(m_SystemPopup, qOverload<const QString&>(&QCompleter::highlighted), settle, [settle] { settle->start(); });
  connect(settle, &QTimer::timeout, this, [this] {
    if (!m_Chosen.code.isEmpty()) return;
    for (int row = 0; row < m_SystemChoices->rowCount(); ++row) {
      const auto* item = m_SystemChoices->item(row);
      if (item->text() != m_System->text()) continue;
      SetSystem({item->data(Qt::UserRole).toString(), item->text(), item->data(Qt::UserRole + 1).toInt()}, {});
      SettingsChanged();
      return;
    }
  });
  connect(m_Unit, qOverload<int>(&QComboBox::activated), this, [this] {
    m_SettingsChosen = true;
    SettingsChanged();
  });
  connect(add, &QPushButton::clicked, this, [this] {
    AddFiles(QFileDialog::getOpenFileNames(this, "Choose files to bring in", m_Folder->text(),
        "Survey files (*.dwg *.csv *.txt *.pdf *.e57 *.las *.laz *.pts *.ptx);;All files (*)"));
  });
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_Create, &QPushButton::clicked, this, &NewProjectDialog::Create);

  if (!m_Options.sources.empty()) {
    const auto& first = m_Options.sources.front();
    SetSystem(first.system, {});
    m_Unit->setCurrentIndex(first.unit);
  }
  ShowFiles();
  AddFiles(m_Options.files);
  m_Name->setFocus();
  m_Name->selectAll();
}

NewProjectForm NewProjectDialog::Form() const {
  NewProjectForm form;
  form.name = m_Name->text().trimmed();
  form.jobNumber = m_Job->text().trimmed();
  form.client = m_Client->text().trimmed();
  form.location = m_Location->text().trimmed();
  form.folder = QDir::fromNativeSeparators(m_Folder->text().trimmed());
  form.source = m_Source->currentIndex();
  form.systemCode = m_Chosen.code;
  form.unit = m_Unit->currentIndex();
  return form;
}

void NewProjectDialog::SetSystem(const NewProjectSystem& system, const QString& from) {
  m_Chosen = system;
  m_System->setText(system.label);
  m_System->setCursorPosition(0);
  if (system.unit >= 0) m_Unit->setCurrentIndex(system.unit);
  Say(m_SystemHint, from.isEmpty() ? QString() : "From " + from, "secondary");
}

void NewProjectDialog::SearchSystems(const QString& text) {
  m_SettingsChosen = true;
  m_Chosen = {};
  m_SystemChoices->clear();
  if (!text.trimmed().isEmpty())
    for (const auto& system : m_Actions.findSystems(text)) {
      auto* item = new QStandardItem(system.label);
      item->setData(system.code, Qt::UserRole);
      item->setData(system.unit, Qt::UserRole + 1);
      item->setToolTip(system.code);
      m_SystemChoices->appendRow(item);
    }
  Say(m_SystemHint, text.trimmed().isEmpty() ? QString()
                    : m_SystemChoices->rowCount() == 0 ? "No coordinate system matches. Try fewer words, or clear the field to choose later."
                                                       : "Pick one from the list, or clear the field to choose later.",
      m_SystemChoices->rowCount() == 0 ? "error" : "secondary");
  // Checking big drawings on every key would stall the typing; a pick or an empty field settles it.
  if (text.trimmed().isEmpty()) SettingsChanged();
  else Validate();
}

void NewProjectDialog::SettingsChanged() {
  if (m_FileRows->count() > 0) ShowFiles();
  else Validate();
}

void NewProjectDialog::AddFiles(const QStringList& paths) {
  if (paths.isEmpty()) return;
  m_Reading << paths;
  Validate();
  QTimer::singleShot(0, this, [this] { ReadNextFile(); });
}

void NewProjectDialog::ReadNextFile() {
  if (m_Reading.isEmpty() || m_Working) return;
  const QString path = m_Reading.front();
  m_Working = true;  // reading a big drawing takes a moment, and must not start twice
  Say(m_Status, "Checking " + QFileInfo(path).fileName() + QString::fromUtf8("…"), "secondary");
  m_Status->repaint();
  NewProjectSystem system;
  int unit = -1;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const bool added = m_Actions.addFile(path, &system, &unit);
  QApplication::restoreOverrideCursor();
  m_Working = false;
  m_Reading.removeFirst();
  // Until the user picks one, the project takes the coordinate system of the first drawing that has one.
  if (added && !m_SettingsChosen && !system.code.isEmpty()) {
    m_SettingsChosen = true;
    const bool same = system.code == m_Chosen.code;
    SetSystem(system, same ? QString() : QFileInfo(path).fileName());
    if (unit >= 0) m_Unit->setCurrentIndex(unit);
  } else if (added && !m_SettingsChosen && !m_UnitFromFile && m_Chosen.code.isEmpty() && unit >= 0) {
    m_UnitFromFile = true;
    m_Unit->setCurrentIndex(unit);
  }
  ShowFiles();
  if (!m_Reading.isEmpty()) QTimer::singleShot(0, this, [this] { ReadNextFile(); });
}

void NewProjectDialog::ShowFiles() {
  const auto rows = m_Actions.checkFiles(Form());
  // The rows are made again, so give the keyboard back to the field it was in.
  int focusRow = -1;
  QString focusName;
  if (const QWidget* focus = focusWidget(); focus && m_FileList->isAncestorOf(focus)) {
    focusRow = m_FileRows->indexOf(focus->parentWidget());
    focusName = focus->objectName();
  }
  while (auto* item = m_FileRows->takeAt(0)) {
    if (auto* old = item->widget()) {
      old->hide();
      old->deleteLater();
    }
    delete item;
  }
  int blocked = 0;
  QString firstBlocked;
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto& file = rows[i];
    const int index = static_cast<int>(i);
    auto* row = new QWidget(m_FileList);
    row->setObjectName(i == 0 ? "projectHomeFirstRow" : "projectHomeRow");
    row->setAttribute(Qt::WA_StyledBackground);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 5, 0, 5);
    line->setSpacing(8);
    auto* box = new QCheckBox(row);
    box->setObjectName("newProjectInclude");
    box->setAccessibleName("Bring in " + file.name);
    box->setToolTip(file.path);
    box->setChecked(file.include);
    connect(box, &QCheckBox::toggled, this, [this, index](bool on) {
      m_Actions.includeFile(index, on);
      QTimer::singleShot(0, this, [this] { ShowFiles(); });
    });
    line->addWidget(box, 0, Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* name = new ElidedLabel(file.name, Qt::ElideMiddle, row);
    name->setObjectName("newProjectFileName");
    name->setToolTip(QDir::toNativeSeparators(file.path));
    text->addWidget(name);
    using Tone = NewProjectRow::Tone;
    auto* note = new QLabel(file.include ? file.note : QString("Left out"), row);
    note->setObjectName("newProjectHint");
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    QtSetTone(note, !file.include ? "secondary" : file.tone == Tone::Error ? "error" : file.tone == Tone::Warning ? "warning" : "secondary");
    text->addWidget(note);
    line->addLayout(text, 1);
    if (file.pointOrder >= 0) {
      auto* columns = new QVBoxLayout;
      columns->setSpacing(1);
      auto* order = new QComboBox(row);
      order->setObjectName("newProjectPointOrder");
      order->setAccessibleName("Column order of " + file.name);
      order->addItems(m_Options.pointOrders);
      order->setCurrentIndex(file.pointOrder);
      connect(order, qOverload<int>(&QComboBox::activated), this, [this, index](int choice) {
        m_Actions.setPointOrder(index, choice);
        QTimer::singleShot(0, this, [this] { ShowFiles(); });
      });
      columns->addWidget(order);
      if (!file.firstPoint.isEmpty()) {
        auto* sample = new QLabel(file.firstPoint, row);
        sample->setObjectName("newProjectHint");
        sample->setToolTip("The first point in the file, read in this order");
        QtSetTone(sample, "secondary");
        columns->addWidget(sample);
      }
      line->addLayout(columns);
    }
    m_FileRows->addWidget(row);
    if (index == focusRow)
      if (auto* field = row->findChild<QWidget*>(focusName)) QTimer::singleShot(0, field, [field] { field->setFocus(); });
    if (file.include && file.tone == Tone::Error && blocked++ == 0) firstBlocked = file.name;
  }
  m_FileList->setVisible(!rows.empty());
  m_FileProblem = blocked == 0 ? QString()
                  : blocked == 1 ? "Untick " + firstBlocked + " or fix it to continue."
                                 : QString("Untick or fix %1 files to continue.").arg(blocked);
  Validate();
}

void NewProjectDialog::Validate() {
  if (m_Working) return;
  const NewProjectForm form = Form();
  if (form.name.isEmpty()) {
    m_PlaceProblem.clear();
    Say(m_NameProblem, m_NameTouched ? "A project needs a name." : "", "error");
    Say(m_FolderHint, {}, "secondary");
  } else if (!m_FolderCheck->isActive()) {
    const auto place = m_Actions.checkPlace(form.folder, form.name);
    m_PlaceProblem = !place.nameProblem.isEmpty() ? "Change the name to continue."
                     : !place.folderProblem.isEmpty() ? "Change the folder to continue." : "";
    Say(m_NameProblem, place.nameProblem, "error");
    Say(m_FolderHint, place.folderProblem.isEmpty() ? place.hint : place.folderProblem,
        place.folderProblem.isEmpty() ? "secondary" : "error");
  }
  const bool systemOpen = m_Chosen.code.isEmpty() && !m_System->text().trimmed().isEmpty();
  const bool unitDiffers = m_Chosen.unit >= 0 && m_Chosen.unit != form.unit;
  Say(m_UnitHint, unitDiffers ? "This coordinate system is in " + m_Options.units.value(m_Chosen.unit).toLower() + "." : QString(), "warning");

  QString why;
  if (!m_Reading.isEmpty()) why = QString::fromUtf8("Checking files…");
  else if (form.name.isEmpty()) why = "Give the project a name to create it.";
  else if (!m_PlaceProblem.isEmpty()) why = m_PlaceProblem;
  else if (systemOpen) why = "Pick a coordinate system or clear that field.";
  else why = m_FileProblem;
  Say(m_Status, why, "secondary");
  m_Create->setEnabled(why.isEmpty());
}

void NewProjectDialog::Create() {
  m_FolderCheck->stop();
  Validate();
  if (!m_Create->isEnabled()) return;
  m_Working = true;
  QWidget* focus = focusWidget();
  m_Body->setEnabled(false);
  m_Create->setEnabled(false);
  m_Create->setText(QString::fromUtf8("Creating…"));
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const auto progress = [this](const QString& file) {
    Say(m_Status, "Bringing in " + file + QString::fromUtf8("…"), "secondary");
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  Say(m_Status, QString::fromUtf8("Creating the project…"), "secondary");
  QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  const QString problem = m_Actions.create(Form(), progress);
  QApplication::restoreOverrideCursor();
  m_Working = false;
  if (problem.isEmpty()) {
    accept();
    return;
  }
  // Nothing was created; everything typed is still here.
  m_Body->setEnabled(true);
  m_Create->setText("Create project");
  ShowFiles();
  if (focus) focus->setFocus();
  Say(m_Status, problem, "error");
}

void NewProjectDialog::done(int result) {
  if (m_Working) return;  // Esc or the close button while the project is being written
  QDialog::done(result);
}

void NewProjectDialog::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  // Back from another program, where the user may have put a file right.
  if (event->type() == QEvent::ActivationChange && isActiveWindow() && !m_Working && !m_FileProblem.isEmpty()) ShowFiles();
}

void NewProjectDialog::MarkDrop(bool over) {
  m_Drop->setProperty("over", over);
  m_Drop->style()->unpolish(m_Drop);
  m_Drop->style()->polish(m_Drop);
}

void NewProjectDialog::dragEnterEvent(QDragEnterEvent* event) {
  if (m_Working || !event->mimeData()->hasUrls()) return;
  event->acceptProposedAction();
  MarkDrop(true);
}

void NewProjectDialog::dragLeaveEvent(QDragLeaveEvent*) { MarkDrop(false); }

void NewProjectDialog::dropEvent(QDropEvent* event) {
  MarkDrop(false);
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls())
    if (url.isLocalFile()) paths << url.toLocalFile();
  if (paths.isEmpty()) return;
  event->acceptProposedAction();
  AddFiles(paths);
}

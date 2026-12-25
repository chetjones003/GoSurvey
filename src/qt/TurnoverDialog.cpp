#include "TurnoverDialog.hpp"

#include "CompanyLogo.hpp"
#include "ProjectFormParts.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <utility>

using namespace projectform;

namespace {

constexpr std::array<const char*, 4> kGroups = {"Sheets, as PDF", "Drawings, as DWG", "Survey points, as CSV", "Other files"};

QPushButton* Link(const QString& text, const QString& spoken, QWidget* parent) {
  auto* link = new QPushButton(text, parent);
  link->setObjectName("projectHomeLink");
  link->setAccessibleName(spoken);
  link->setFlat(true);
  link->setAutoDefault(false);
  link->setCursor(Qt::PointingHandCursor);
  return link;
}

QLabel* Text(const QString& text, const char* objectName, const char* tone, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setObjectName(objectName);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  if (tone) QtSetTone(label, tone);
  return label;
}

}  // namespace

TurnoverDialog::TurnoverDialog(TurnoverOptions options, TurnoverActions actions, QWidget* parent)
    : QDialog(parent), m_Options(std::move(options)), m_Actions(std::move(actions)) {
  setObjectName("turnoverDialog");
  setWindowTitle("Create turnover");
  setWindowModality(Qt::WindowModal);
  setAcceptDrops(true);
  setMinimumSize(520, 400);
  const QSize room = parent ? parent->window()->size() - QSize(60, 40) : QSize(660, 640);
  resize(std::min(660, room.width()), std::min(640, room.height()));

  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  m_Pages = new QStackedWidget(this);
  m_Scroll = new QScrollArea(m_Pages);
  m_Scroll->setObjectName("newProjectScroll");
  m_Scroll->setFrameShape(QFrame::NoFrame);
  m_Scroll->setWidgetResizable(true);
  m_Scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_Body = new QWidget(m_Scroll);
  m_Body->setObjectName("newProjectBody");
  m_Body->setProperty("wheelNeedsFocus", true);
  auto* page = new QVBoxLayout(m_Body);
  page->setContentsMargins(16, 12, 16, 8);
  page->setSpacing(8);
  m_Scroll->setWidget(m_Body);
  m_Pages->addWidget(m_Scroll);
  outer->addWidget(m_Pages, 1);

  page->addWidget(Text(QString::fromUtf8("One file to send from %1. The project remembers what went in it, so you can see later "
                                         "what has changed since.").arg(m_Options.project), "turnoverLead", "secondary", m_Body));

  auto* who = Card(m_Body);
  auto* grid = FieldGrid(who);
  grid->setColumnStretch(1, 1);
  m_Recipient = new QLineEdit(m_Options.recipient, who);
  m_Recipient->setObjectName("turnoverRecipient");
  m_Recipient->setPlaceholderText("Who receives it, such as Miller Land Co.");
  m_Recipient->setAcceptDrops(false);
  OfferValues(m_Recipient, m_Options.recipients);
  m_RecipientHint = Hint(who);
  m_Package = new QComboBox(who);
  m_Package->setObjectName("turnoverPackage");
  m_FileName = new QLineEdit(who);
  m_FileName->setObjectName("turnoverFileName");
  m_FileName->setAcceptDrops(false);
  m_NameHint = Hint(who);
  auto* zip = Text(".zip", "turnoverZip", "secondary", who);
  zip->setWordWrap(false);
  grid->addWidget(Caption("To", m_Recipient, who), 0, 0);
  grid->addWidget(m_Recipient, 0, 1, 1, 2);
  grid->addWidget(m_RecipientHint, 1, 1, 1, 2);
  grid->addWidget(Caption("Send", m_Package, who), 2, 0);
  grid->addWidget(m_Package, 2, 1, 1, 2);
  grid->addWidget(Caption("File name", m_FileName, who), 3, 0);
  grid->addWidget(m_FileName, 3, 1);
  grid->addWidget(zip, 3, 2);
  grid->addWidget(m_NameHint, 4, 1, 1, 2);
  m_Sender = new QLineEdit(m_Options.sender.name, who);
  m_Sender->setObjectName("turnoverSender");
  m_Sender->setPlaceholderText("Your company, for the contents page (optional)");
  m_Sender->setAcceptDrops(false);
  m_Logo = new QToolButton(who);
  m_Logo->setObjectName("turnoverLogo");
  m_SenderHint = Hint(who);
  grid->addWidget(Caption("Prepared by", m_Sender, who), 5, 0);
  grid->addWidget(m_Sender, 5, 1);
  grid->addWidget(m_Logo, 5, 2);
  grid->addWidget(m_SenderHint, 6, 1, 1, 2);
  ShowLogo();
  page->addWidget(who);

  auto* what = Card(m_Body);
  auto* whatLayout = new QVBoxLayout(what);
  whatLayout->setContentsMargins(12, 10, 12, 10);
  whatLayout->setSpacing(4);
  m_List = new QWidget(what);
  m_List->setObjectName("turnoverLines");
  m_Lines = new QVBoxLayout(m_List);
  m_Lines->setContentsMargins(0, 0, 0, 0);
  m_Lines->setSpacing(0);
  whatLayout->addWidget(m_List);
  m_Drop = new QFrame(what);
  m_Drop->setObjectName("newProjectDrop");
  auto* drop = new QHBoxLayout(m_Drop);
  drop->setContentsMargins(12, 8, 12, 8);
  drop->setSpacing(4);
  auto* dropText = new QLabel("Drop a report or any other file here, or", m_Drop);
  QtSetTone(dropText, "secondary");
  auto* add = Link("browse", "Browse for other files to put in", m_Drop);
  drop->addStretch(1);
  drop->addWidget(dropText);
  drop->addWidget(add);
  drop->addStretch(1);
  whatLayout->addSpacing(4);
  whatLayout->addWidget(m_Drop);
  whatLayout->addWidget(Text("A contents page with the coordinate system and units is always added.", "newProjectHint", "secondary", what));
  page->addWidget(what);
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
  m_Cancel = new QPushButton("Cancel", footerFrame);
  m_Cancel->setObjectName("turnoverCancel");
  m_Create = new QPushButton("Create turnover", footerFrame);
  m_Create->setObjectName("turnoverCreate");
  m_Create->setProperty("primaryAction", true);
  m_Create->setDefault(true);
  footer->addWidget(m_Status, 1);
  footer->addWidget(m_Cancel);
  footer->addWidget(m_Create);
  outer->addWidget(footerFrame);

  connect(m_Recipient, &QLineEdit::textChanged, this, [this](const QString& text) {
    m_RecipientTouched = true;
    m_Actions.setRecipient(text.trimmed());
    if (!m_NameTouched) m_FileName->setText(m_Actions.suggestedName());
    ShowPackages();
    ShowLines();
  });
  connect(m_Logo, &QToolButton::clicked, this, [this] {
    if (m_Options.sender.logo.isNull()) PickLogo();
  });
  connect(m_FileName, &QLineEdit::textEdited, this, [this] {
    m_NameTouched = true;
    Validate();
  });
  connect(m_Package, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    Later([this, index] { m_Actions.pickPackage(index); });
  });
  connect(add, &QPushButton::clicked, this, [this] {
    const QStringList paths = QFileDialog::getOpenFileNames(this, "Choose files to put in the package");
    if (!paths.isEmpty()) Later([this, paths] { m_Actions.addFiles(paths); });
  });
  connect(m_Cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_Create, &QPushButton::clicked, this, &TurnoverDialog::Create);

  m_Actions.setRecipient(m_Recipient->text().trimmed());
  m_FileName->setText(m_Actions.suggestedName());
  ShowPackages();
  ShowLines();
  m_Recipient->setFocus();
  m_Recipient->selectAll();
  QTimer::singleShot(0, this, [this] { ReadNext(); });
}

void TurnoverDialog::Later(std::function<void()> change) {
  QTimer::singleShot(0, this, [this, change = std::move(change)] {
    if (m_Working || m_Made) return;
    change();
    ShowPackages();
    ShowLines();
    ReadNext();
  });
}

void TurnoverDialog::ReadNext() {
  if (m_Working || m_Made) return;
  const QString name = m_Actions.nextToRead();
  if (name.isEmpty()) return;
  m_Working = true;  // reading a big drawing takes a moment, and must not start twice
  Say(m_Status, QString::fromUtf8("Looking for sheets in %1…").arg(name), "secondary");
  m_Create->setEnabled(false);
  m_Status->repaint();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  m_Actions.readNext();
  QApplication::restoreOverrideCursor();
  m_Working = false;
  ShowLines();
  QTimer::singleShot(0, this, [this] { ReadNext(); });
}

void TurnoverDialog::PickLogo() {
  const QString path = QFileDialog::getOpenFileName(this, "Choose your logo", {}, CompanyLogoFilter());
  if (path.isEmpty()) return;
  QString problem;
  const QImage logo = ReadCompanyLogo(path, &problem);
  if (!logo.isNull()) {
    m_Options.sender.logo = logo;
    ShowLogo();
  }
  Say(m_SenderHint, problem, "error");
}

/// The button is the logo itself, on white as the page will show it, once there is one.
void TurnoverDialog::ShowLogo() {
  const QImage& logo = m_Options.sender.logo;
  auto* old = m_Logo->menu();
  if (logo.isNull()) {
    m_Logo->setMenu(nullptr);
    m_Logo->setPopupMode(QToolButton::DelayedPopup);
    m_Logo->setIcon({});
    m_Logo->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_Logo->setText(QString::fromUtf8("Add logo…"));
    m_Logo->setAccessibleName("Add your logo");
    m_Logo->setToolTip("Put your logo at the top of the contents page. SVG, PNG, JPG, BMP or GIF.");
  } else {
    constexpr int kTall = 20, kPad = 3;
    const qreal dpr = devicePixelRatioF();
    const QSize fit = logo.size().scaled(110, kTall, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    const QSize plate = fit + QSize(2 * kPad, kTall - fit.height() + 2 * kPad);
    QPixmap shown(plate * dpr);
    shown.setDevicePixelRatio(dpr);
    shown.fill(Qt::white);
    QPainter painter(&shown);
    painter.drawImage(QRectF(QPointF(kPad, (plate.height() - fit.height()) / 2.0), QSizeF(fit)),
                      logo.scaled(fit * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.end();
    m_Logo->setIconSize(plate);
    m_Logo->setIcon(shown);
    m_Logo->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_Logo->setText({});
    m_Logo->setAccessibleName("Your logo: change or remove it");
    m_Logo->setToolTip("Your logo, at the top of the contents page. Click to change or remove it.");
    auto* menu = new QMenu(m_Logo);
    connect(menu->addAction(QString::fromUtf8("Change logo…")), &QAction::triggered, this, [this] { PickLogo(); });
    connect(menu->addAction("Remove logo"), &QAction::triggered, this, [this] {
      m_Options.sender.logo = {};
      ShowLogo();
      Say(m_SenderHint, {}, "secondary");
    });
    m_Logo->setMenu(menu);
    m_Logo->setPopupMode(QToolButton::InstantPopup);
  }
  if (old) old->deleteLater();
}

void TurnoverDialog::ShowPackages() {
  const auto packages = m_Actions.packages();
  m_Package->clear();
  m_Package->addItems(packages.names);
  m_Package->setCurrentIndex(packages.current);
}

void TurnoverDialog::ShowLines() {
  const auto lines = m_Actions.lines();
  // The lines are made again, so give the keyboard back to the field it was in, and keep the page where it is.
  const int position = m_Scroll->verticalScrollBar()->value();
  int focusLine = -1;
  QString focusName;
  if (const QWidget* focus = focusWidget(); focus && m_List->isAncestorOf(focus)) {
    focusLine = focus->parentWidget()->property("line").toInt();
    focusName = focus->objectName();
  }
  m_List->setUpdatesEnabled(false);
  while (auto* item = m_Lines->takeAt(0)) {
    if (auto* old = item->widget()) {
      old->hide();
      old->deleteLater();
    }
    delete item;
  }
  m_Chosen = 0;
  int group = -1;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    const int id = line.id;
    const bool first = static_cast<int>(line.group) != group;
    if (first) {
      group = static_cast<int>(line.group);
      auto* heading = Text(kGroups[static_cast<size_t>(group)], "newProjectHeading", nullptr, m_List);
      heading->setContentsMargins(0, m_Lines->count() ? 10 : 0, 0, 2);
      m_Lines->addWidget(heading);
    }
    auto* row = new QWidget(m_List);
    row->setObjectName(first ? "projectHomeFirstRow" : "projectHomeRow");
    row->setAttribute(Qt::WA_StyledBackground);
    row->setProperty("line", id);
    auto* across = new QHBoxLayout(row);
    across->setContentsMargins(0, 5, 0, 5);
    across->setSpacing(8);
    auto* box = new QCheckBox(row);
    box->setObjectName("turnoverInclude");
    box->setAccessibleName("Put in " + line.name);
    box->setToolTip(line.tip.toHtmlEscaped());
    box->setChecked(line.include && line.available);
    box->setEnabled(line.available);
    connect(box, &QCheckBox::toggled, this, [this, id](bool on) {
      Later([this, id, on] { m_Actions.include(id, on); });
    });
    across->addWidget(box, 0, line.note.isEmpty() ? Qt::AlignVCenter : Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* name = new ElidedLabel(line.name, Qt::ElideMiddle, row);
    name->setObjectName("newProjectFileName");
    name->setToolTip(line.tip.toHtmlEscaped());
    text->addWidget(name);
    using Tone = TurnoverLine::Tone;
    if (!line.note.isEmpty())
      text->addWidget(Text(line.note, "newProjectHint", line.tone == Tone::Error ? "error" : line.tone == Tone::Warning ? "warning" : "secondary", row));
    across->addLayout(text, 1);
    if (line.unsaved) {
      auto* save = Link("Save it", "Save " + line.name, row);
      connect(save, &QPushButton::clicked, this, [this, id] { Later([this, id] { m_Actions.save(id); }); });
      across->addWidget(save);
    }
    if (line.sheets.size() > 1) {
      const auto on = std::count_if(line.sheetOn.begin(), line.sheetOn.end(), [](char s) { return s != 0; });
      auto* pick = new QToolButton(row);
      pick->setObjectName("turnoverSheets");
      pick->setPopupMode(QToolButton::InstantPopup);
      pick->setText(on == line.sheets.size() ? QString("All %1 sheets").arg(on) : QString("%1 of %2 sheets").arg(on).arg(line.sheets.size()));
      pick->setAccessibleName("Sheets of " + line.name);
      pick->setToolTip("Choose which sheets go in");
      auto* menu = new QMenu(pick);
      for (int s = 0; s < line.sheets.size(); ++s) {
        QString label = line.sheets[s];
        auto* action = menu->addAction(label.replace('&', "&&"));
        action->setCheckable(true);
        action->setChecked(line.sheetOn[static_cast<size_t>(s)] != 0);
        connect(action, &QAction::toggled, this, [this, id, s](bool checked) {
          Later([this, id, s, checked] { m_Actions.includeSheet(id, s, checked); });
        });
      }
      pick->setMenu(menu);
      across->addWidget(pick);
    }
    if (line.points) {
      auto* order = new QComboBox(row);
      order->setObjectName("turnoverPointOrder");
      order->setAccessibleName("Column order of the point file");
      order->setToolTip("P point number, N northing, E easting, Z elevation, D description");
      order->addItems(m_Options.pointOrders);
      order->setCurrentIndex(line.pointOrder);
      connect(order, qOverload<int>(&QComboBox::activated), this, [this](int choice) { m_Actions.pickPointOrder(choice); });
      across->addWidget(order);
    }
    m_Lines->addWidget(row);
    if (id == focusLine)
      if (auto* field = row->findChild<QWidget*>(focusName)) field->setFocus();
    if (line.include && line.available) ++m_Chosen;
  }
  for (const QString& remark : m_Actions.remarks()) {
    auto* label = Text(remark, "newProjectHint", "secondary", m_List);
    label->setContentsMargins(0, 6, 0, 0);
    m_Lines->addWidget(label);
  }
  m_List->setUpdatesEnabled(true);
  m_Lines->activate();
  QTimer::singleShot(0, this, [this, position] { m_Scroll->verticalScrollBar()->setValue(position); });
  Validate();
}

void TurnoverDialog::Validate() {
  if (m_Working || m_Made) return;
  const bool nobody = m_Recipient->text().trimmed().isEmpty();
  Say(m_RecipientHint, nobody && m_RecipientTouched ? "Say who receives this turnover." : "", "error");
  const QString nameProblem = m_Actions.nameProblem(m_FileName->text().trimmed());
  Say(m_NameHint, nameProblem.isEmpty() ? QString("Kept in the project's Turnovers folder.") : nameProblem,
      nameProblem.isEmpty() ? "secondary" : "error");
  QString why;
  const QString reading = m_Actions.nextToRead();
  if (!reading.isEmpty()) why = QString::fromUtf8("Looking for sheets…");
  else if (nobody) why = "Say who it is for to create it.";
  else if (!nameProblem.isEmpty()) why = "Change the file name to continue.";
  else if (m_Chosen == 0) why = "Tick at least one thing to hand over.";
  Say(m_Status, why.isEmpty() ? QString("%1 file%2 and a contents page").arg(m_Chosen).arg(m_Chosen == 1 ? "" : "s") : why, "secondary");
  m_Create->setEnabled(why.isEmpty());
}

void TurnoverDialog::Create() {
  if (m_Made) return;
  Validate();
  if (m_Working || !m_Create->isEnabled()) return;
  m_Working = true;
  QWidget* focus = focusWidget();
  m_Body->setEnabled(false);
  m_Create->setEnabled(false);
  m_Create->setText(QString::fromUtf8("Creating…"));
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const auto progress = [this](const QString& name) {
    Say(m_Status, QString::fromUtf8("Adding %1…").arg(name), "secondary");
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  Say(m_Status, QString::fromUtf8("Creating the package…"), "secondary");
  QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  TurnoverMade made;
  const QString problem = m_Actions.create(m_Recipient->text().trimmed(), m_FileName->text().trimmed(),
                                           {m_Sender->text().trimmed(), m_Options.sender.logo}, progress, &made);
  QApplication::restoreOverrideCursor();
  m_Working = false;
  if (problem.isEmpty()) {
    ShowMade(made);
    return;
  }
  // Nothing was created; everything chosen is still here.
  m_Body->setEnabled(true);
  m_Create->setText("Create turnover");
  ShowLines();
  if (focus) focus->setFocus();
  Say(m_Status, problem, "error");
}

void TurnoverDialog::ShowMade(const TurnoverMade& made) {
  m_Made = true;
  auto* scroll = new QScrollArea(m_Pages);
  scroll->setObjectName("newProjectScroll");
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new QWidget(scroll);
  body->setObjectName("newProjectBody");
  auto* page = new QVBoxLayout(body);
  page->setContentsMargins(16, 16, 16, 8);
  page->setSpacing(8);
  auto* title = new QLabel("Turnover created", body);
  title->setProperty("dialogTitle", true);
  page->addWidget(title);
  page->addWidget(Text(made.summary, "turnoverSummary", "secondary", body));
  auto* card = Card(body);
  auto* list = new QVBoxLayout(card);
  list->setContentsMargins(12, 10, 12, 10);
  list->setSpacing(4);
  auto* file = new ElidedLabel(QFileInfo(made.path).fileName(), Qt::ElideMiddle, card);
  file->setObjectName("newProjectFileName");
  file->setToolTip(QDir::toNativeSeparators(made.path).toHtmlEscaped());
  list->addWidget(file);
  for (const QString& name : made.files) {
    auto* label = new ElidedLabel(name, Qt::ElideMiddle, card);
    label->setObjectName("newProjectHint");
    QtSetTone(label, "secondary");
    list->addWidget(label);
  }
  page->addWidget(card);
  page->addStretch(1);
  scroll->setWidget(body);
  m_Pages->addWidget(scroll);
  m_Pages->setCurrentWidget(scroll);
  Say(m_Status, {}, "secondary");
  m_Cancel->setText("Close");
  m_Create->setText("Show in folder");
  m_Create->setEnabled(true);
  disconnect(m_Create, nullptr, this, nullptr);
  connect(m_Create, &QPushButton::clicked, this, [this, path = made.path] {
    m_Actions.showInFolder(path);
    accept();
  });
  m_Create->setFocus();
}

void TurnoverDialog::done(int result) {
  if (m_Working) return;  // Esc or the close button while the package is being written
  QDialog::done(result);
}

void TurnoverDialog::MarkDrop(bool over) {
  m_Drop->setProperty("over", over);
  m_Drop->style()->unpolish(m_Drop);
  m_Drop->style()->polish(m_Drop);
}

void TurnoverDialog::dragEnterEvent(QDragEnterEvent* event) {
  if (m_Working || m_Made || !event->mimeData()->hasUrls()) return;
  event->acceptProposedAction();
  MarkDrop(true);
}

void TurnoverDialog::dragLeaveEvent(QDragLeaveEvent*) { MarkDrop(false); }

void TurnoverDialog::dropEvent(QDropEvent* event) {
  MarkDrop(false);
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls())
    if (url.isLocalFile()) paths << url.toLocalFile();
  if (paths.isEmpty()) return;
  event->acceptProposedAction();
  Later([this, paths] { m_Actions.addFiles(paths); });
}

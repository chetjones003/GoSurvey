#include "EditorCustomToolbars.hpp"

#include <GoSurvey/Qt/QtFilePicker.hpp>

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
constexpr auto kCustomToolbarSettings = "editor/customToolbars";
constexpr auto kToolbarFileFilter = "GoSurvey toolbar (*.gstoolbar);;All files (*)";
constexpr qint64 kMaxToolbarFileBytes = 1024 * 1024;
constexpr qsizetype kMaxToolbarEntries = 256;

QStringList EncodedDisplayModes() {
  return {"icons", "text", "iconsAndText"};
}

bool SameToolbarName(const QString& first, const QString& second) {
  return first.compare(second, Qt::CaseInsensitive) == 0;
}
} // namespace

QJsonObject EditorCustomToolbars::Encode(const Definition& toolbar) {
  QJsonArray entries;
  for (const auto& entry : toolbar.entries)
    entries.append(entry.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(entry));
  return {
      {"name", toolbar.name},
      {"display", EncodedDisplayModes().at(static_cast<int>(toolbar.display))},
      {"entries", entries},
  };
}

bool EditorCustomToolbars::Decode(const QJsonObject& object, Definition& toolbar) {
  toolbar.name = object.value("name").toString().trimmed();
  const auto display = EncodedDisplayModes().indexOf(object.value("display").toString());
  if (toolbar.name.isEmpty() || toolbar.name.size() > 120 || display < 0 || !object.value("entries").isArray())
    return false;
  const auto entries = object.value("entries").toArray();
  if (entries.size() > kMaxToolbarEntries) return false;
  toolbar.display = static_cast<Display>(display);
  for (const auto& value : entries) {
    if (value.isNull()) {
      toolbar.entries.append(QString());
      continue;
    }
    const QString id = value.toString();
    if (id.isEmpty() || id.size() > 128 || std::any_of(id.begin(), id.end(), [](QChar ch) {
          return ch.isSpace() || ch.category() == QChar::Other_Control;
        }))
      return false;
    toolbar.entries.append(id.toLower());
  }
  return true;
}

class EditorCustomToolbars::Dialog final : public QDialog {
 public:
  explicit Dialog(EditorCustomToolbars& owner)
    : QDialog(&owner.m_Window), definitions(owner.m_Definitions), m_Owner(owner) {
    setWindowTitle("Customize Toolbars");
    resize(780, 490);
    auto* layout = new QVBoxLayout(this);
    auto* columns = new QHBoxLayout;
    layout->addLayout(columns, 1);

    auto* toolbarColumn = new QVBoxLayout;
    columns->addLayout(toolbarColumn, 1);
    toolbarColumn->addWidget(new QLabel("Toolbars", this));
    m_Bars = new QListWidget(this);
    m_Bars->setAccessibleName("Toolbars");
    toolbarColumn->addWidget(m_Bars, 1);
    auto* toolbarControls = new QHBoxLayout;
    toolbarColumn->addLayout(toolbarControls);
    auto* create = AddButton(toolbarControls, "New", "customToolbarNew");
    m_Delete = AddButton(toolbarControls, "Delete");
    auto* transfer = new QHBoxLayout;
    toolbarColumn->addLayout(transfer);
    auto* import = AddButton(transfer, "Import…", "customToolbarImport");
    m_Export = AddButton(transfer, "Export…", "customToolbarExport");

    auto* commandColumn = new QVBoxLayout;
    columns->addLayout(commandColumn, 2);
    auto* commandsLabel = new QLabel("&Available commands", this);
    commandColumn->addWidget(commandsLabel);
    m_Search = new QLineEdit(this);
    commandsLabel->setBuddy(m_Search);
    m_Search->setAccessibleName("Search available commands");
    m_Search->setPlaceholderText("Search commands");
    commandColumn->addWidget(m_Search);
    m_Commands = new QListWidget(this);
    m_Commands->setObjectName("customToolbarCommands");
    m_Commands->setAccessibleName("Available commands");
    m_Commands->setIconSize({20, 20});
    commandColumn->addWidget(m_Commands, 1);
    m_Add = AddButton(commandColumn, "Add Command", "customToolbarAdd");
    for (const auto& command : owner.m_Commands) {
      const QString title = command.label.compare(command.id, Qt::CaseInsensitive) == 0
          ? command.label : command.label + " (" + command.id.toUpper() + ")";
      auto* row = new QListWidgetItem(owner.IconFor(command), title, m_Commands);
      row->setToolTip(command.description);
      row->setData(Qt::UserRole, command.id);
      row->setData(Qt::UserRole + 1, title + " " + command.description + " " + command.aliases);
    }
    m_Commands->sortItems();

    m_Details = new QWidget(this);
    columns->addWidget(m_Details, 2);
    auto* detailColumn = new QVBoxLayout(m_Details);
    detailColumn->setContentsMargins(0, 0, 0, 0);
    auto* nameLabel = new QLabel("&Name", m_Details);
    m_Name = new QLineEdit(m_Details);
    m_Name->setObjectName("customToolbarName");
    m_Name->setMaxLength(120);
    nameLabel->setBuddy(m_Name);
    detailColumn->addWidget(nameLabel);
    detailColumn->addWidget(m_Name);
    auto* displayRow = new QHBoxLayout;
    auto* displayLabel = new QLabel("&Buttons", m_Details);
    m_Display = new QComboBox(m_Details);
    m_Display->addItems({"Icons only", "Text only", "Icons and text"});
    displayLabel->setBuddy(m_Display);
    displayRow->addWidget(displayLabel);
    displayRow->addWidget(m_Display, 1);
    detailColumn->addLayout(displayRow);
    m_Entries = new QListWidget(m_Details);
    m_Entries->setObjectName("customToolbarEntries");
    m_Entries->setAccessibleName("Toolbar buttons");
    m_Entries->setIconSize({20, 20});
    detailColumn->addWidget(m_Entries, 1);
    auto* entryControls = new QHBoxLayout;
    detailColumn->addLayout(entryControls);
    auto* separator = AddButton(entryControls, "Add Separator");
    m_Remove = AddButton(entryControls, "Remove");
    auto* reorder = new QHBoxLayout;
    detailColumn->addLayout(reorder);
    m_Up = AddButton(reorder, "Move Up");
    m_Down = AddButton(reorder, "Move Down");

    m_Status = new QLabel(this);
    m_Status->setWordWrap(true);
    layout->addWidget(m_Status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
      for (qsizetype i = 0; i < definitions.size(); ++i) {
        const auto& toolbar = definitions.at(i);
        if (toolbar.name.isEmpty() || FindName(toolbar.name, i) >= 0) {
          m_Bars->setCurrentRow(static_cast<int>(i));
          m_Status->setText("Give each toolbar a unique name.");
          m_Name->setFocus();
          return;
        }
      }
      accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(create, &QPushButton::clicked, this, [this] {
      Definition toolbar{QUuid::createUuid(), UniqueName("New toolbar"), Display::Icons, {}};
      definitions.append(toolbar);
      ReloadBars(definitions.size() - 1);
      m_Name->setFocus();
      m_Name->selectAll();
    });
    connect(m_Delete, &QPushButton::clicked, this, [this] {
      const auto index = m_Bars->currentRow();
      definitions.removeAt(index);
      ReloadBars(std::min<qsizetype>(index, definitions.size() - 1));
      m_Status->setText("Click Save to delete the toolbar.");
    });
    connect(m_Bars, &QListWidget::currentRowChanged, this, [this] { ShowSelected(); });
    connect(m_Name, &QLineEdit::textEdited, this, [this](const QString& name) {
      Selected().name = name.trimmed();
      m_Bars->currentItem()->setText(Selected().name.isEmpty() ? "(Unnamed toolbar)" : Selected().name);
      UpdateControls();
    });
    connect(m_Display, &QComboBox::activated, this, [this](int index) {
      Selected().display = static_cast<Display>(index);
    });
    connect(m_Search, &QLineEdit::textChanged, this, [this](const QString& query) {
      auto* current = m_Commands->currentItem();
      for (int i = 0; i < m_Commands->count(); ++i) {
        auto* item = m_Commands->item(i);
        item->setHidden(!item->data(Qt::UserRole + 1).toString().contains(query.trimmed(), Qt::CaseInsensitive));
      }
      if (current && current->isHidden()) m_Commands->setCurrentItem(nullptr);
      if (!m_Commands->currentItem()) m_Commands->scrollToTop();
      UpdateControls();
    });
    connect(m_Commands, &QListWidget::currentItemChanged, this, [this] { UpdateControls(); });
    connect(m_Entries, &QListWidget::currentRowChanged, this, [this] { UpdateControls(); });
    connect(m_Add, &QPushButton::clicked, this, [this] { AddCommand(); });
    connect(m_Commands, &QListWidget::itemDoubleClicked, this, [this] {
      if (m_Add->isEnabled()) AddCommand();
    });
    connect(separator, &QPushButton::clicked, this, [this] { AddEntry({}); });
    connect(m_Remove, &QPushButton::clicked, this, [this] {
      const int index = m_Entries->currentRow();
      Selected().entries.removeAt(index);
      ReloadEntries(std::min<qsizetype>(index, Selected().entries.size() - 1));
    });
    connect(m_Up, &QPushButton::clicked, this, [this] { MoveEntry(-1); });
    connect(m_Down, &QPushButton::clicked, this, [this] { MoveEntry(1); });
    connect(import, &QPushButton::clicked, this, [this] { Import(); });
    connect(m_Export, &QPushButton::clicked, this, [this] { Export(); });
    ReloadBars(definitions.isEmpty() ? -1 : 0);
  }

  QList<Definition> definitions;

 private:
  QPushButton* AddButton(QBoxLayout* layout, const QString& label, const QString& name = {}) {
    auto* button = new QPushButton(label, this);
    button->setObjectName(name);
    button->setAutoDefault(false);
    layout->addWidget(button);
    return button;
  }

  Definition& Selected() { return definitions[m_Bars->currentRow()]; }

  qsizetype FindName(const QString& name, qsizetype except = -1) const {
    for (qsizetype i = 0; i < definitions.size(); ++i)
      if (i != except && SameToolbarName(definitions.at(i).name, name)) return i;
    return -1;
  }

  QString UniqueName(const QString& base) const {
    QString name = base;
    for (int i = 2; FindName(name) >= 0; ++i) {
      const QString suffix = " (" + QString::number(i) + ")";
      name = base.left(120 - suffix.size()) + suffix;
    }
    return name;
  }

  void ReloadBars(qsizetype row) {
    m_Bars->clear();
    for (const auto& toolbar : std::as_const(definitions))
      m_Bars->addItem(toolbar.name.isEmpty() ? "(Unnamed toolbar)" : toolbar.name);
    m_Bars->setCurrentRow(static_cast<int>(row));
    ShowSelected();
  }

  void ShowSelected() {
    const bool selected = m_Bars->currentRow() >= 0;
    m_Details->setEnabled(selected);
    m_Name->setText(selected ? Selected().name : QString());
    m_Display->setCurrentIndex(selected ? static_cast<int>(Selected().display) : -1);
    ReloadEntries(-1);
  }

  void ReloadEntries(qsizetype row) {
    m_Entries->clear();
    if (m_Bars->currentRow() >= 0)
      for (const auto& entry : std::as_const(Selected().entries)) {
        const auto command = m_Owner.m_CommandIndex.value(entry, -1);
        if (entry.isEmpty()) m_Entries->addItem("— Separator —");
        else if (command < 0) m_Entries->addItem(entry.toUpper() + " (unavailable)");
        else {
          const auto& known = m_Owner.m_Commands.at(command);
          new QListWidgetItem(m_Owner.IconFor(known), known.label, m_Entries);
        }
      }
    m_Entries->setCurrentRow(static_cast<int>(row));
    UpdateControls();
  }

  void UpdateControls() {
    const bool selected = m_Bars->currentRow() >= 0;
    const auto* command = m_Commands->currentItem();
    const int entry = m_Entries->currentRow();
    m_Delete->setEnabled(selected);
    m_Export->setEnabled(selected && !Selected().name.isEmpty());
    m_Add->setEnabled(selected && command && !command->isHidden());
    m_Remove->setEnabled(selected && entry >= 0);
    m_Up->setEnabled(selected && entry > 0);
    m_Down->setEnabled(selected && entry >= 0 && entry + 1 < m_Entries->count());
  }

  void AddCommand() { AddEntry(m_Commands->currentItem()->data(Qt::UserRole).toString()); }

  void AddEntry(const QString& entry) {
    const auto index = Selected().entries.size();
    if (index >= kMaxToolbarEntries) {
      m_Status->setText("A toolbar can have up to " + QString::number(kMaxToolbarEntries) + " buttons and separators.");
      return;
    }
    Selected().entries.append(entry);
    ReloadEntries(index);
  }

  void MoveEntry(int offset) {
    const int index = m_Entries->currentRow();
    Selected().entries.swapItemsAt(index, index + offset);
    ReloadEntries(index + offset);
  }

  void Import() {
    const auto path = QtFilePicker::getOpenFileName(this, "Import Toolbar", {}, kToolbarFileFilter);
    if (!path.isEmpty()) ImportFile(path);
  }

  void ImportFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      m_Status->setText("Could not open the toolbar file.");
      return;
    }
    const auto data = file.read(kMaxToolbarFileBytes + 1);
    const auto object = QJsonDocument::fromJson(data).object();
    Definition toolbar;
    if (data.size() > kMaxToolbarFileBytes || object.value("format") != QJsonValue("GoSurveyToolbar") ||
        object.value("version") != QJsonValue(1) || !Decode(object.value("toolbar").toObject(), toolbar)) {
      m_Status->setText("This file is not a supported GoSurvey toolbar.");
      return;
    }
    const auto existing = FindName(toolbar.name);
    if (existing >= 0) {
      QMessageBox prompt(QMessageBox::Question, "Toolbar Name Already Exists",
                         "A toolbar named “" + toolbar.name + "” already exists.", QMessageBox::NoButton, this);
      prompt.setTextFormat(Qt::PlainText);
      auto* keep = prompt.addButton("Keep Both", QMessageBox::AcceptRole);
      auto* replace = prompt.addButton("Replace", QMessageBox::DestructiveRole);
      auto* cancel = prompt.addButton(QMessageBox::Cancel);
      prompt.setDefaultButton(keep);
      prompt.setEscapeButton(cancel);
      prompt.exec();
      if (prompt.clickedButton() == replace) {
        toolbar.id = definitions.at(existing).id;
        definitions[existing] = toolbar;
        ReloadBars(existing);
        m_Status->setText("Click Save to replace the existing toolbar.");
        return;
      }
      if (prompt.clickedButton() != keep) return;
      toolbar.name = UniqueName(toolbar.name);
    }
    toolbar.id = QUuid::createUuid();
    definitions.append(toolbar);
    ReloadBars(definitions.size() - 1);
    m_Status->setText("Click Save to add the imported toolbar.");
  }

  void Export() {
    const auto path = QtFilePicker::getSaveFileName(this, "Export Toolbar", {}, kToolbarFileFilter);
    if (path.isEmpty()) return;
    QSaveFile file(path);
    const auto data = QJsonDocument(QJsonObject{
        {"format", "GoSurveyToolbar"}, {"version", 1}, {"toolbar", Encode(Selected())},
    }).toJson();
    if (data.size() > kMaxToolbarFileBytes || !file.open(QIODevice::WriteOnly) ||
        file.write(data) != data.size() || !file.commit()) {
      m_Status->setText("Could not export the toolbar.");
      return;
    }
    m_Status->setText("Toolbar exported.");
  }

  EditorCustomToolbars& m_Owner;
  QWidget* m_Details = nullptr;
  QLabel* m_Status = nullptr;
  QListWidget* m_Bars = nullptr;
  QListWidget* m_Commands = nullptr;
  QListWidget* m_Entries = nullptr;
  QLineEdit* m_Search = nullptr;
  QLineEdit* m_Name = nullptr;
  QComboBox* m_Display = nullptr;
  QPushButton* m_Delete = nullptr;
  QPushButton* m_Export = nullptr;
  QPushButton* m_Add = nullptr;
  QPushButton* m_Remove = nullptr;
  QPushButton* m_Up = nullptr;
  QPushButton* m_Down = nullptr;
};

EditorCustomToolbars::EditorCustomToolbars(QMainWindow& window, QMenu& view, const QSettings& settings,
                                           QList<Command> commands, std::function<void(const QString&)> submit,
                                           std::function<void()> saveLayout, QIcon (*icon)(const QString&))
  : QObject(&window), m_Window(window), m_Menu(view.addMenu("Toolbars")), m_Commands(std::move(commands)),
    m_Submit(std::move(submit)), m_SaveLayout(std::move(saveLayout)), m_Icon(icon) {
  m_Menu->addAction("Customize Toolbars…", this, &EditorCustomToolbars::Customize);
  m_MenuSeparator = m_Menu->addSeparator();
  for (qsizetype i = 0; i < m_Commands.size(); ++i) m_CommandIndex.insert(m_Commands.at(i).id, i);
  const auto stored = QJsonDocument::fromJson(settings.value(kCustomToolbarSettings).toByteArray()).array();
  for (const auto& value : stored) {
    const auto object = value.toObject();
    Definition definition;
    definition.id = QUuid::fromString(object.value("id").toString());
    if (definition.id.isNull() || !Decode(object, definition)) continue;
    if (std::any_of(m_Definitions.begin(), m_Definitions.end(), [&](const Definition& existing) {
          return existing.id == definition.id || SameToolbarName(existing.name, definition.name);
        }))
      continue;
    m_Definitions.append(std::move(definition));
  }
  UpdateToolbars();
  connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
    QTimer::singleShot(0, this, &EditorCustomToolbars::RecoverFloatingToolbars);
  });
}

void EditorCustomToolbars::Customize() {
  Dialog dialog(*this);
  if (dialog.exec() != QDialog::Accepted) return;
  m_Definitions = std::move(dialog.definitions);
  UpdateToolbars();
  if (m_SaveLayout) m_SaveLayout();
}

void EditorCustomToolbars::Save(QSettings& settings) const {
  QJsonArray stored;
  for (const auto& toolbar : m_Definitions) {
    auto object = Encode(toolbar);
    object.insert("id", toolbar.id.toString(QUuid::WithoutBraces));
    stored.append(object);
  }
  settings.setValue(kCustomToolbarSettings, QJsonDocument(stored).toJson(QJsonDocument::Compact));
}

QIcon EditorCustomToolbars::IconFor(const Command& command) const {
  return m_Icon && !command.iconPath.isEmpty() ? m_Icon(command.iconPath) : QIcon();
}

void EditorCustomToolbars::UpdateToolbars() {
  m_MenuSeparator->setVisible(!m_Definitions.isEmpty());
  auto existing = std::exchange(m_Toolbars, {});
  for (auto* toolbar : existing) m_Menu->removeAction(toolbar->toggleViewAction());
  bool startNewRow = existing.isEmpty();
  for (const auto& definition : m_Definitions) {
    auto* toolbar = existing.take(definition.id);
    if (!toolbar) {
      toolbar = new QToolBar(&m_Window);
      toolbar->setObjectName("customToolbar_" + definition.id.toString(QUuid::WithoutBraces));
      toolbar->setIconSize({20, 20});
      if (std::exchange(startNewRow, false)) m_Window.addToolBarBreak(Qt::TopToolBarArea);
      m_Window.addToolBar(Qt::TopToolBarArea, toolbar);
      toolbar->show();
    }
    m_Toolbars.insert(definition.id, toolbar);
    toolbar->setWindowTitle(definition.name);
    toolbar->toggleViewAction()->setText(QString(definition.name).replace('&', "&&"));
    toolbar->setToolButtonStyle(definition.display == Display::Text ? Qt::ToolButtonTextOnly
        : definition.display == Display::IconsAndText ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    const auto oldActions = toolbar->actions();
    toolbar->clear();
    qDeleteAll(oldActions);
    for (const auto& id : definition.entries) {
      if (id.isEmpty()) {
        toolbar->addSeparator();
        continue;
      }
      const auto index = m_CommandIndex.value(id, -1);
      const Command* command = index >= 0 ? &m_Commands.at(index) : nullptr;
      const auto icon = command ? IconFor(*command) : QIcon();
      auto* action = toolbar->addAction(icon, command ? command->label : id.toUpper());
      if (command) {
        if (!command->iconPath.isEmpty()) action->setProperty("cadIcon", command->iconPath);
        const QString shortcut = command->id.toUpper();
        action->setToolTip(command->description.isEmpty() ? shortcut : shortcut + " — " + command->description);
        connect(action, &QAction::triggered, this, [this, id] { m_Submit(id); });
      } else {
        action->setEnabled(false);
        action->setToolTip(id.toUpper() + " is unavailable in this version of GoSurvey.");
      }
      if (auto* button = qobject_cast<QToolButton*>(toolbar->widgetForAction(action))) {
        button->setAttribute(Qt::WA_AlwaysShowToolTips);
        if (icon.isNull()) button->setToolButtonStyle(Qt::ToolButtonTextOnly);
      }
    }
    m_Menu->addAction(toolbar->toggleViewAction());
  }
  for (auto* toolbar : existing) {
    m_Window.removeToolBar(toolbar);
    delete toolbar;
  }
}

void EditorCustomToolbars::RecoverFloatingToolbars() {
  auto* destination = m_Window.screen();
  if (!destination) return;
  const auto screens = QGuiApplication::screens();
  const QRect available = destination->availableGeometry();
  QPoint next = available.topLeft() + QPoint(16, 16);
  for (const auto& definition : std::as_const(m_Definitions)) {
    auto* toolbar = m_Toolbars.value(definition.id);
    if (!toolbar->isFloating()) continue;
    const QRect frame = toolbar->frameGeometry();
    const QRect dragArea(frame.topLeft(), QSize(std::min(frame.width(), 64), std::min(frame.height(), 24)));
    const bool reachable = std::any_of(screens.cbegin(), screens.cend(),
        [&](QScreen* screen) { return screen->availableGeometry().contains(dragArea); });
    if (reachable) continue;
    toolbar->move(next);
    next.ry() += frame.height() + 8;
    if (next.y() >= available.bottom() - 32) {
      next.setY(available.top() + 16);
      next.setX(std::min(next.x() + 32, available.right() - 32));
    }
  }
}

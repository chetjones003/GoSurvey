#pragma once

#include <QHash>
#include <QIcon>
#include <QObject>
#include <QStringList>
#include <QUuid>

#include <functional>

class QAction;
class QJsonObject;
class QMainWindow;
class QMenu;
class QSettings;
class QToolBar;

class EditorCustomToolbars final : public QObject {
 public:
  struct Command {
    QString id;
    QString label;
    QString description;
    QString aliases;
    QString iconPath;
  };

  EditorCustomToolbars(QMainWindow& window, QMenu& view, const QSettings& settings,
                      QList<Command> commands, std::function<void(const QString&)> submit,
                      std::function<void()> saveLayout = {}, QIcon (*icon)(const QString&) = nullptr);

  void Save(QSettings& settings) const;
  void RecoverFloatingToolbars();

 private:
  enum class Display { Icons, Text, IconsAndText };
  struct Definition {
    QUuid id;
    QString name;
    Display display = Display::Icons;
    QStringList entries;  // An empty entry is a separator.
  };
  class Dialog;

  static QJsonObject Encode(const Definition& toolbar);
  static bool Decode(const QJsonObject& object, Definition& toolbar);
  QIcon IconFor(const Command& command) const;
  void Customize();
  void UpdateToolbars();

  QMainWindow& m_Window;
  QMenu* m_Menu;
  QAction* m_MenuSeparator;
  QList<Command> m_Commands;
  QHash<QString, qsizetype> m_CommandIndex;
  std::function<void(const QString&)> m_Submit;
  std::function<void()> m_SaveLayout;
  QIcon (*m_Icon)(const QString&);
  QList<Definition> m_Definitions;
  QHash<QUuid, QToolBar*> m_Toolbars;
};

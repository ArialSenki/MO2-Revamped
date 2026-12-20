// MO2 Revamped: stand-ins for the windows, the plugin container and Nexus that
// instancesetup.cpp uses (not shipped). coverage.ps1 force-includes this into every
// translation unit of instancesetup_test, and the include guards below keep the real
// headers out. Everything they are asked is written to is_fakes::calls; the test says
// how each window is answered.
#pragma once

#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED
#define MODORGANIZER_CREATEINSTANCEDIALOGPAGES_INCLUDED
#define MODORGANIZER_INSTANCEMANAGERDIALOG_INCLUDED
#define NEXUSINTERFACE_H
#define PLUGINCONTAINER_H

#include <iplugingame.h>

#include <QDialog>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <vector>

class Settings;
class OrganizerCore;

namespace is_fakes
{
inline QStringList calls;
// the game plugins the plugin container loads
inline std::vector<MOBase::IPluginGame*> games;

// the answer of the New instance window, and what it chose
inline bool acceptCreate = false;
inline MOBase::IPluginGame* createdGame = nullptr;
inline QString createdFolder;
inline QString createdVariant;

// the answer of the instance manager, and what choosing an instance there does
inline bool acceptManager = false;
inline std::function<void()> onSelect;
}  // namespace is_fakes

class NexusInterface
{
public:
  explicit NexusInterface(Settings*) { is_fakes::calls << "nexus"; }
};

class PluginContainer
{
public:
  explicit PluginContainer(OrganizerCore*) {}
  void loadPlugins() { is_fakes::calls << "plugins"; }

  MOBase::IPluginGame* game(const QString& name) const
  {
    for (auto* g : is_fakes::games) {
      if (g->gameName().compare(name, Qt::CaseInsensitive) == 0) {
        return g;
      }
    }
    return nullptr;
  }

  template <class T>
  std::vector<T*> plugins() const
  {
    return std::vector<T*>(is_fakes::games.begin(), is_fakes::games.end());
  }
};

namespace cid
{
class GamePage
{
public:
  void lockToGame(MOBase::IPluginGame* game, const QString& note,
                  const QString& goneFolder)
  {
    is_fakes::calls << QString("lock %1|%2|%3")
                           .arg(game ? game->gameName() : QString("-"), note,
                                goneFolder);
  }
  void select(MOBase::IPluginGame* game, const QString& dir = {})
  {
    is_fakes::calls << QString("select %1 %2")
                           .arg(game ? game->gameName() : QString("-"), dir);
  }
};

class VariantsPage
{};
}  // namespace cid

class CreateInstanceDialog
{
public:
  struct CreationInfo
  {
    MOBase::IPluginGame* game = nullptr;
    QString gameLocation;
    QString gameVariant;
  };

  CreateInstanceDialog(const PluginContainer&, QWidget*)
  {
    is_fakes::calls << "new instance";
  }

  template <class T>
  T* getPage()
  {
    return &m_gamePage;
  }

  template <class T>
  void setSinglePage(const QString& instanceName)
  {
    is_fakes::calls << QString("single %1 %2")
                           .arg(std::is_same_v<T, cid::GamePage> ? "game" : "variant",
                                instanceName);
  }

  void show() {}
  void activateWindow() {}
  void raise() {}
  int exec()
  {
    if (!is_fakes::acceptCreate) {
      return QDialog::Rejected;
    }
    if (is_fakes::onSelect) {
      is_fakes::onSelect();
    }
    return QDialog::Accepted;
  }
  CreationInfo creationInfo() const
  {
    return {is_fakes::createdGame, is_fakes::createdFolder, is_fakes::createdVariant};
  }

private:
  cid::GamePage m_gamePage;
};

class InstanceManagerDialog
{
public:
  explicit InstanceManagerDialog(PluginContainer&) { is_fakes::calls << "manager"; }
  void setRestartOnSelect(bool b)
  {
    is_fakes::calls << QString("restart on select %1").arg(b);
  }
  void show() {}
  void activateWindow() {}
  void raise() {}
  int exec()
  {
    if (!is_fakes::acceptManager) {
      return QDialog::Rejected;
    }
    if (is_fakes::onSelect) {
      is_fakes::onSelect();
    }
    return QDialog::Accepted;
  }
};

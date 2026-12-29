// MO2 Revamped: stand-ins for what modlistview.cpp and the mod list's proxies ask of the rest
// of the program (not shipped): the core, the profile, the plugin list, the filters' panel, the
// list's commands and menus, and the instance manager. coverage.ps1 force-includes this into
// every translation unit of modlistview_test (moc runs on it), and the include guards below
// keep the real headers out. The settings, the mod list, its proxies and delegates are real.
#pragma once

#define ORGANIZERCORE_H
#define PROFILE_H
#define MAINWINDOW_H
#define MODORGANIZER_CATEGORIESLIST_INCLUDED
#define MODLISTVIEWACTIONS_H
#define MODLISTCONTEXTMENU_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define PLUGINLIST_H

#include <guessedvalue.h>
#include <imodinterface.h>
#include <moddatacontent.h>

#include <QDir>
#include <QFile>
#include <QMenu>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace MOShared
{
class DirectoryEntry;
}

class CategoryFactory;
class MainWindow;
class ModList;
class ModListView;
class PluginListView;
class Settings;
namespace Ui
{
class MainWindow;
}

// the profile: which mods are on and their order, by name (filled by the test, read through
// the functions the test defines, which know the mods)
class Profile
{
public:
  static constexpr int MinimumPriority = 0;
  static constexpr int MaximumPriority = std::numeric_limits<int>::max();

  std::map<QString, bool> enabled;
  std::vector<QString> order;
  std::map<QString, QVariant> stored;

  size_t numMods() const;
  bool modEnabled(unsigned int index) const;
  int getModPriority(unsigned int index) const;
  const std::map<int, unsigned int>& getAllIndexesByPriority();

  void storeSetting(const QString& section, const QString& name, const QVariant& value)
  {
    stored[section + "/" + name] = value;
  }
  QVariant setting(const QString& section, const QString& name,
                   const QVariant& fallback) const
  {
    const auto it = stored.find(section + "/" + name);
    return it == stored.end() ? fallback : it->second;
  }

private:
  std::map<int, unsigned int> m_byPriority;
};

#include "modlist.h"
#include "modlistsortproxy.h"

// the contents the game knows: 1 and 2
class FakeContents
{
public:
  std::vector<MOBase::ModDataContent::Content> all{
      {1, "Plugins", ":/MO/gui/content/plugin"},
      {2, "Textures", ":/MO/gui/content/texture"}};

  template <class Fn>
  void forEachContentIn(const std::set<int>& ids, const Fn& fn) const
  {
    for (const auto& c : all) {
      if (ids.count(c.id())) {
        fn(c);
      }
    }
  }
  template <class In, class Out>
  void forEachContentInOrOut(const std::set<int>& ids, const In& in, const Out& out) const
  {
    for (const auto& c : all) {
      if (ids.count(c.id())) {
        in(c);
      } else {
        out(c);
      }
    }
  }
  const MOBase::ModDataContent::Content* findById(int id) const
  {
    for (const auto& c : all) {
      if (c.id() == id) {
        return &c;
      }
    }
    return nullptr;
  }
};

class PluginList
{
public:
  std::map<unsigned int, QString> names;
  std::vector<std::vector<unsigned int>> highlighted;

  // the mods of the last highlight (none when there was none)
  std::vector<unsigned int> last() const
  {
    return highlighted.empty() ? std::vector<unsigned int>() : highlighted.back();
  }
  void highlightPlugins(const std::vector<unsigned int>& mods,
                        const MOShared::DirectoryEntry*)
  {
    highlighted.push_back(mods);
  }
  QString getName(unsigned int index) const
  {
    const auto it = names.find(index);
    return it == names.end() ? QString() : it->second;
  }
};

class OrganizerCore : public QObject
{
  Q_OBJECT

public:
  Settings* m_settings           = nullptr;
  ModList* m_list                = nullptr;
  Profile* m_profile             = nullptr;
  PluginList m_plugins;
  MOShared::DirectoryEntry* m_directory = nullptr;
  FakeContents contents;
  QString root;

  // what the view asked for, in order
  QStringList calls;
  bool refuse          = false;
  bool replacedByNew   = false;
  bool createdIsNew    = true;
  bool createFails     = false;
  // makes the mod createMod() hands out (the test knows how to make a mod)
  std::function<MOBase::IModInterface*(const QString&)> makeMod;

  Settings& settings() const { return *m_settings; }
  ModList* modList() const { return m_list; }
  Profile* currentProfile() const { return m_profile; }
  PluginList* pluginList() { return &m_plugins; }
  MOShared::DirectoryEntry* directoryStructure() const { return m_directory; }
  const FakeContents& modDataContents() const { return contents; }

  QString modsPath() const { return root + "/mods"; }
  QString basePath() const { return root + "/base"; }
  // true: the instance names no overwrite folder
  bool noOverwrite = false;
  QString overwritePath() const
  {
    return noOverwrite ? QString() : root + "/overwrite";
  }

  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name, bool finish)
  {
    calls << QString("create %1 %2").arg(static_cast<const QString&>(name)).arg(finish);
    return createFails ? nullptr : makeMod(name);
  }
  bool createdModReplaced() const { return replacedByNew; }
  bool createdModIsNew() const { return createdIsNew; }
  void finishCreatedMod(bool keep) { calls << QString("finish %1").arg(keep); }
  void refresh() { calls << "refresh"; }
  bool refuseUserInstall() { return refuse; }
  void installDownload(int row, int priority)
  {
    calls << QString("download %1 %2").arg(row).arg(priority);
  }
  void installArchive(const QString& path, int priority, bool reinstall, void*)
  {
    calls << QString("archive %1 %2 %3").arg(path).arg(priority).arg(reinstall);
  }
  void installDownloads(const QStringList& names, int priority)
  {
    calls << QString("downloads %1 %2").arg(names.join('+')).arg(priority);
  }
  void installArchives(const QStringList& paths, int priority = -1)
  {
    calls << QString("archives %1 %2").arg(paths.join('+')).arg(priority);
  }

signals:
  void modInstalled(const QString& name);
  void profileChanged(Profile* oldProfile, Profile* newProfile);
};

class FilterList : public QObject
{
  Q_OBJECT

public:
  static inline FilterList* last = nullptr;
  QStringList calls;
  std::vector<ModListSortProxy::Criteria> selected;
  std::function<void()> onRefresh;

  FilterList(Ui::MainWindow*, OrganizerCore&, CategoryFactory&) { last = this; }

  void restoreState(const Settings&) { calls << "restore"; }
  void saveState(Settings&) const
  {
    const_cast<FilterList*>(this)->calls << "save";
  }
  void clearSelection() { calls << "clear"; }
  void select(const std::vector<ModListSortProxy::Criteria>& criteria)
  {
    selected = criteria;
    calls << "select";
    emit criteriaChanged(criteria);
  }
  void refresh()
  {
    calls << "refresh";
    if (onRefresh) {
      onRefresh();
    }
  }

signals:
  void criteriaChanged(std::vector<ModListSortProxy::Criteria> criteria);
  void optionsChanged(ModListSortProxy::FilterMode mode,
                      ModListSortProxy::SeparatorsMode sep);
};

#include "modinfodialogfwd.h"

// the list's commands: recorded, with the mods' names resolved by the test
class ModListViewActions : public QObject
{
  Q_OBJECT

public:
  enum class CopyResult
  {
    Copied,
    Failed,
    Cancelled
  };

  static inline QStringList calls;
  // what the copy of a dropped folder does, and what it leaves in the target
  static inline CopyResult copyResult = CopyResult::Copied;
  static inline QStringList copyWrites;
  static inline bool throwOnInfo = false;
  static inline bool throwOnVisit = false;
  static inline std::function<QString(const QModelIndexList&)> describe;

  ModListViewActions(OrganizerCore&, FilterList&, CategoryFactory&, ModListView*,
                     PluginListView*, MainWindow*)
  {}

  static CopyResult copyFolder(QWidget*, const QString& source, const QString& target,
                               const QString&, QString* error)
  {
    calls << QString("copy %1 %2").arg(source, target);
    for (const QString& name : copyWrites) {
      QFile f(target + "/" + name);
      if (f.open(QIODevice::WriteOnly)) {
        f.write("x");
      }
    }
    if (copyResult == CopyResult::Failed && error) {
      *error = "disk on fire";
    }
    return copyResult;
  }
  void displayModInformation(unsigned int index, ModInfoTabIDs tab) const
  {
    calls << QString("info %1 %2").arg(index).arg(static_cast<int>(tab));
    if (throwOnInfo) {
      throw std::runtime_error("info broke");
    }
  }
  void removeMods(const QModelIndexList& indices) const
  {
    calls << "remove " + describe(indices);
  }
  void visitNexusOrWebPage(const QModelIndexList& indices) const
  {
    calls << "visit " + describe(indices);
    if (throwOnVisit) {
      throw std::runtime_error("visit broke");
    }
  }
  void openExplorer(const QModelIndexList& indices) const
  {
    calls << "explore " + describe(indices);
  }
  void clearOverwrite() const { calls << "clearOverwrite"; }
};

// the menus: exec() waits until the test's hook returns or the menu is closed. The view's
// friend, which lets the test reach what the view keeps private (see Peek in the test)
class ModListContextMenu : public QMenu
{
  Q_OBJECT

public:
  static inline QStringList shown;
  static inline std::function<void(ModListContextMenu*)> hook;
  static inline int throwKind = 0;
  bool wasClosed              = false;

  ModListContextMenu(const QModelIndex& index, OrganizerCore&, CategoryFactory*,
                     ModListView*)
  {
    if (throwKind == 1) {
      throw std::runtime_error("menu broke");
    }
    if (throwKind == 2) {
      throw 42;
    }
    shown << QString("mod %1").arg(index.row());
  }
  void exec(const QPoint&)
  {
    if (hook) {
      hook(this);
    }
  }

  // the view's private parts, for the test
  struct Peek;

protected:
  void closeEvent(QCloseEvent* event) override
  {
    wasClosed = true;
    QMenu::closeEvent(event);
  }
};

class ModListGlobalContextMenu : public QMenu
{
public:
  ModListGlobalContextMenu(OrganizerCore&, ModListView*, QWidget* = nullptr) {}
  void exec(const QPoint&) { ModListContextMenu::shown << "global"; }
};

class Instance
{
public:
  QString m_directory;
  QString directory() const { return m_directory; }
  QString iniPath() const { return QDir(m_directory).filePath("ModOrganizer.ini"); }
  QString commandLineIdentifier() const { return QDir(m_directory).dirName(); }
  bool isPortable() const { return false; }
};

class InstanceManager
{
public:
  QString current;  // empty: no current instance
  QString globalRoot;

  static InstanceManager& singleton()
  {
    static InstanceManager m;
    return m;
  }
  std::unique_ptr<Instance> currentInstance() const
  {
    if (current.isEmpty()) {
      return nullptr;
    }
    auto i         = std::make_unique<Instance>();
    i->m_directory = current;
    return i;
  }
  QString globalInstancesRootPath() const { return globalRoot; }
};

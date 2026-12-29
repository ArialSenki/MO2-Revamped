/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef EXECUTABLESLIST_H
#define EXECUTABLESLIST_H

#include "executableinfo.h"

#include <functional>
#include <map>
#include <optional>
#include <vector>

#include <QFileInfo>
#include <QMetaType>
#include <QStringList>
#include <QVariant>

namespace MOBase
{
class IPluginGame;
class ExecutableInfo;
}  // namespace MOBase
class Settings;

/*!
 * @brief Information about an executable
 **/
class Executable
{
public:
  enum Flag
  {
    ShowInToolbar      = 0x02,
    UseApplicationIcon = 0x04,
    Hide               = 0x08,
    // MO2 Revamped: on a real deployment (deploymentapi.h), start it with the
    // VFS anyway instead of on the files put in place
    UseVfsWhenDeployed = 0x10
  };

  Q_DECLARE_FLAGS(Flags, Flag);

  Executable(QString title = {});

  /**
   * @brief Executable from plugin
   */
  Executable(const MOBase::ExecutableInfo& info, Flags flags);

  const QString& title() const;
  const QFileInfo& binaryInfo() const;
  const QString& arguments() const;
  const QString& steamAppID() const;
  const QString& workingDirectory() const;
  Flags flags() const;

  Executable& title(const QString& s);
  Executable& binaryInfo(const QFileInfo& fi);
  Executable& arguments(const QString& s);
  Executable& steamAppID(const QString& s);
  Executable& workingDirectory(const QString& s);
  Executable& flags(Flags f);

  bool isShownOnToolbar() const;
  void setShownOnToolbar(bool state);
  bool usesOwnIcon() const;
  bool hide() const;

  void mergeFrom(const Executable& other);

private:
  QString m_title;
  QFileInfo m_binaryInfo;
  QString m_arguments;
  QString m_steamAppID;
  QString m_workingDirectory;
  Flags m_flags;
};

/*!
 * @brief List of executables configured to by started from MO
 **/
class ExecutablesList
{
public:
  using vector_type    = std::vector<Executable>;
  using iterator       = vector_type::iterator;
  using const_iterator = vector_type::const_iterator;

  /**
   * standard container interface
   */
  iterator begin();
  const_iterator begin() const;
  iterator end();
  const_iterator end() const;
  std::size_t size() const;
  bool empty() const;

  /**
   * @brief initializes the list from the settings and the given plugin
   **/
  void load(const MOBase::IPluginGame* game, const Settings& settings);

  /**
   * @brief the same, with what load() reads from the settings handed over: the
   *        saved executables, the plugin executables the user removed or renamed
   *        and the mods folder
   **/
  void loadFrom(const MOBase::IPluginGame* game,
                const std::vector<std::map<QString, QVariant>>& saved,
                const QStringList& removedPluginExecutables, const QString& modsPath);

  /**
   * @brief re-adds all the executables from the plugin and renames existing
   *        executables that are in the way
   * @return the renamed entries, as (old title, new title)
   **/
  std::vector<std::pair<QString, QString>>
  resetFromPlugin(MOBase::IPluginGame const* game);

  /**
   * @brief adds the plugin's executables that are not in the list yet, as on
   *        startup; a plugin can offer new ones while MO2 runs (a launcher
   *        that came with a mod just installed)
   * @param skippedTitles titles the user removed or renamed, never added back
   * @param modsPath the mods folder: a missing path is only moved to the
   *        plugin's new one when both are the same file in a renamed mod
   * @return whether any executable was added
   **/
  bool addMissingFromPlugin(MOBase::IPluginGame const* game,
                            const QStringList& skippedTitles, const QString& modsPath);

  /**
   * @brief adds the plugin's executables missing from the game folder that a
   *        mod's Root folder has (the script extender a collection installs
   *        there), pointing at that copy
   * @return whether any executable was added
   **/
  bool addFromModRoots(MOBase::IPluginGame const* game,
                       const QStringList& skippedTitles, const QString& modsPath);

  /**
   * @brief which mods' Root folders addFromModRoots() may take a program from:
   *        the ones enabled in the profile in use. Without one, none is
   **/
  void setRootModFilter(std::function<bool(const QString& mod)> enabled);

  /**
   * returns the executables provided by the game plugin. Include missing
   * binaries only when tracking removed or renamed program titles.
   **/
  std::vector<Executable> getPluginExecutables(MOBase::IPluginGame const* game,
                                                bool includeMissing = false) const;

  /**
   * @brief writes the current list to the settings
   */
  void store(Settings& settings);

  /**
   * @brief what store() writes to the settings
   */
  std::vector<std::map<QString, QVariant>> toSaved() const;

  /**
   * @brief get an executable by name
   *
   * @param title the title of the executable to look up
   * @return the executable
   * @exception runtime_error will throw an exception if the executable is not found
   **/
  const Executable& get(const QString& title) const;

  /**
   * @brief find an executable by its name
   *
   * @param title the title of the executable to look up
   * @return the executable
   * @exception runtime_error will throw an exception if the name is not correct
   **/
  Executable& get(const QString& title);

  /**
   * @brief find an executable by a fileinfo structure
   * @param info the info object to search for
   * @return the executable
   * @exception runtime_error will throw an exception if the name is not correct
   */
  Executable& getByBinary(const QFileInfo& info);

  /**
   * @brief returns an iterator for the given executable by title, or end();
   *        titles are compared ignoring case unless `caseSensitive` is true
   */
  iterator find(const QString& title, bool caseSensitive = false);
  const_iterator find(const QString& title, bool caseSensitive = false) const;

  /**
   * @brief determine if an executable exists
   * @param title the title of the executable to look up
   * @return true if the executable exists, false otherwise
   **/
  bool titleExists(const QString& title) const;

  /**
   * @brief add a new executable to the list
   * @param executable
   */
  void setExecutable(const Executable& executable);

  /**
   * @brief remove the executable with the specified file name. This needs to
   *        be an absolute file path
   *
   * @param title title of the executable to remove
   * @note if the executable name is invalid, nothing happens. There is no way
   *       to determine if this was successful
   **/
  void remove(const QString& title);

  /**
   * returns a title that starts with the given prefix and does not clash with
   * an existing executable, may fail
   */
  std::optional<QString> makeNonConflictingTitle(const QString& prefix);

private:
  std::function<bool(const QString&)> m_RootModEnabled;
  enum SetFlags
  {
    // executables having the same name as existing ones are ignored
    IgnoreExisting = 1,

    // executables having the same name are merged
    MergeExisting,

    // an existing executable with the same name is renamed
    MoveExisting
  };

  std::vector<Executable> m_Executables;

  /**
   * @brief add a new executable to the list
   * @param executable
   */
  // `renamed`, if given, gets (old title, new title) of an entry MoveExisting renamed
  void setExecutable(const Executable& exe, SetFlags flags,
                     std::vector<std::pair<QString, QString>>* renamed = nullptr);

  /**
   * called when MO is still using the old custom executables from 2.2.0
   **/
  void upgradeFromCustom(const MOBase::IPluginGame* game);

  // logs all executables
  //
  void dump() const;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(Executable::Flags)

#endif  // EXECUTABLESLIST_H

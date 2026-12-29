// MO2 Revamped: what the mod list asks of the rest of the program (the current profile, the plugin
// container, the game's features, the settings, the contents of mods, the install of script
// extenders and the windows that ask the user), as one interface. OrganizerModListHost implements
// it by forwarding to them; the tests of modlist.cpp implement it with a fake, so the model
// compiles and runs without OrganizerCore, Profile or MainWindow.
#pragma once

#include "modlistdropinfo.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "shared/util.h"

namespace MOBase
{
class IProfile;
}

class IModListHost
{
public:
  virtual ~IModListHost() = default;

  // ---- the current profile
  // whether there is one (the model shows nothing without)
  virtual bool hasProfile() const = 0;
  virtual bool modEnabled(unsigned int modIndex) const = 0;
  virtual int modPriority(unsigned int modIndex) const = 0;
  // moves the mod; priority is the one it got; whether it moved
  virtual bool setModPriority(unsigned int modIndex, int& priority) = 0;
  virtual void setModEnabled(unsigned int modIndex, bool enabled) = 0;
  virtual void setModsEnabled(const QList<unsigned int>& toEnable,
                              const QList<unsigned int>& toDisable) = 0;
  virtual void cancelModlistWrite() = 0;
  virtual void writeModlist() = 0;
  // whether it is saved; a failure has been told
  virtual bool writeModlistNow(bool onlyIfPending) = 0;
  // reads the mods' states again after mods were removed
  virtual void refreshModStatus() = 0;
  // tells the views that these mods are on again
  virtual void modStatusChanged(const QList<unsigned int>& modIndices) = 0;
  // the mods of a profile (the current one for none) by their priority; none when there is
  // no such profile
  virtual std::optional<std::map<int, unsigned int>>
  modsByPriority(MOBase::IProfile* profile) const = 0;

  // ---- the game, the plugins and the settings
  // the folders next to the data folder the managed game has
  virtual QStringList secondaryDataFolders() const = 0;
  // the name of the game plugin with this short name; none when there is no such plugin
  virtual std::optional<QString> gameNameOf(const QString& shortName) const = 0;
  // the contents the mods can have: (icon resource, name); none when the game has no
  // such feature
  virtual std::vector<std::pair<QString, QString>> modContents() const = 0;
  // the files MO2 copied into the game folder for the mod in this folder (a script
  // extender's loader and DLLs), and removing them; the ones that couldn't be removed
  virtual QStringList scriptExtenderFiles(const QString& modPath) const = 0;
  virtual QStringList removeScriptExtenderFiles(const QStringList& files) = 0;
  // the "colorSeparatorScrollbar" setting: separators mark their color on the scroll bar
  virtual bool separatorScrollbarColors() const = 0;
  // what a drop needs to tell what is dropped
  virtual ModListDropInfo::Environment dropEnvironment() const = 0;
  // the text of a mod's notes as HTML that loads nothing
  virtual QString notesHtml(const QString& notes) const = 0;

  // ---- the user
  // a message that goes away by itself
  virtual void showMessage(const QString& message) = 0;
  virtual void reportError(const QString& message) = 0;
  // "MO2 copied these files for the mod: send them to the Recycle Bin too?" for mods removed
  // together; whether yes
  virtual bool askRemoveScriptExtenderFiles(const QString& displayName,
                                            const QStringList& fileNames) = 0;
  // the same for a mod removed alone, with the choice in the window of the removal:
  // none when cancelled, else whether the files go too
  virtual std::optional<bool>
  askRemoveWithScriptExtender(const QString& displayName, const QStringList& fileNames) = 0;
  // "Remove the mod? Its folder goes to the Recycle Bin" (No is the default)
  virtual bool askRemove(const QString& displayName, bool single) = 0;
  // these files couldn't be removed from the game folder
  virtual void warnScriptExtenderFilesKept(const QStringList& failed) = 0;
  // the folders to the Recycle Bin (or for good where the bin can't take them)
  virtual MOShared::ShellRemoveResult removeFolders(const QStringList& paths) = 0;
};

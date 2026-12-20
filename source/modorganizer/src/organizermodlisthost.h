// MO2 Revamped: the mod list's host (modlisthost.h) for the running program: each call goes to the
// current profile, OrganizerCore, the plugin container, the settings or the windows that used to be
// called from modlist.cpp itself.
#ifndef ORGANIZERMODLISTHOST_H
#define ORGANIZERMODLISTHOST_H

#include "modlisthost.h"

class OrganizerCore;
class PluginContainer;
class Profile;

class OrganizerModListHost : public IModListHost
{
public:
  explicit OrganizerModListHost(OrganizerCore& core);

  // the profile the mod list shows (none while there is no profile)
  void setProfile(Profile* profile);
  void setPluginContainer(PluginContainer* pluginContainer);

  bool hasProfile() const override;
  bool modEnabled(unsigned int modIndex) const override;
  int modPriority(unsigned int modIndex) const override;
  bool setModPriority(unsigned int modIndex, int& priority) override;
  void setModEnabled(unsigned int modIndex, bool enabled) override;
  void setModsEnabled(const QList<unsigned int>& toEnable,
                      const QList<unsigned int>& toDisable) override;
  void cancelModlistWrite() override;
  void writeModlist() override;
  bool writeModlistNow(bool onlyIfPending) override;
  void refreshModStatus() override;
  void modStatusChanged(const QList<unsigned int>& modIndices) override;
  std::optional<std::map<int, unsigned int>>
  modsByPriority(MOBase::IProfile* profile) const override;

  QStringList secondaryDataFolders() const override;
  std::optional<QString> gameNameOf(const QString& shortName) const override;
  std::vector<std::pair<QString, QString>> modContents() const override;
  QStringList scriptExtenderFiles(const QString& modPath) const override;
  QStringList removeScriptExtenderFiles(const QStringList& files) override;
  bool separatorScrollbarColors() const override;
  ModListDropInfo::Environment dropEnvironment() const override;
  QString notesHtml(const QString& notes) const override;

  void showMessage(const QString& message) override;
  void reportError(const QString& message) override;
  bool askRemoveScriptExtenderFiles(const QString& displayName,
                                    const QStringList& fileNames) override;
  std::optional<bool> askRemoveWithScriptExtender(const QString& displayName,
                                                  const QStringList& fileNames) override;
  bool askRemove(const QString& displayName, bool single) override;
  void warnScriptExtenderFilesKept(const QStringList& failed) override;
  MOShared::ShellRemoveResult removeFolders(const QStringList& paths) override;

private:
  OrganizerCore& m_Core;
  Profile* m_Profile                 = nullptr;
  PluginContainer* m_PluginContainer = nullptr;
};

#endif  // ORGANIZERMODLISTHOST_H

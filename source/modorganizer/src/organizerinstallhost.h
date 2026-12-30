// MO2 Revamped: the installation manager's host (installhost.h) for the running program:
// each call goes to the plugin container, the mod list, the settings, NexusInterface, the
// game's script extender or the windows that used to be called from installationmanager.cpp
// itself.
#ifndef ORGANIZERINSTALLHOST_H
#define ORGANIZERINSTALLHOST_H

#include "installhost.h"

class OrganizerCore;
class PluginContainer;

class OrganizerInstallHost : public IInstallHost
{
public:
  explicit OrganizerInstallHost(OrganizerCore& core);

  void setPluginContainer(const PluginContainer* pluginContainer);

  std::unique_ptr<Archive> createArchive() override;
  std::vector<MOBase::IPluginInstaller*> installers() const override;
  bool isInstallerEnabled(MOBase::IPluginInstaller* installer) const override;

  bool keepBackupOnInstall() const override;
  void setKeepBackupOnInstall(bool keep) override;
  std::optional<int> categoryFor(int nexusCategory, const QString& gameName) const override;

  void parseNexusFileName(const QString& fileName, QString& modName, int& modID,
                          QString& version) const override;
  void interpretNexusFileName(const QString& fileName, QString& modName,
                              int& modID) const override;

  std::optional<QString> installationFileOf(const QString& modName) const override;
  void setRepository(const QString& modName, const QString& repository) override;

  std::optional<QString> askText(QWidget* parent, const QString& title,
                                 const QString& text, const QString& label,
                                 const QString& value, bool password,
                                 std::function<QString(const QString&)> problem) override;
  std::optional<OverwriteAnswer> askOverwrite(QWidget* parent, const QString& modName,
                                              bool backup) override;
  void notify(QWidget* parent, const QString& title, const QString& text) override;
  bool moveToRecycleBin(const QStringList& paths, QWidget* parent) override;

  QString findWinRAR() override;
  QString winrarVersion(const QString& winrar) override;
  bool winrarPatched(const QString& winrar) override;
  bool winrarExtract(QWidget* parent, const QString& winrar, const QString& archivePath,
                     const QString& destination, QString& error,
                     bool& incomplete) override;

  std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() override;
  QString scriptExtenderName(const MOBase::ScriptExtender& extender) override;
  QString scriptExtenderPrefix(const MOBase::ScriptExtender& extender) override;
  QDir scriptExtenderDir(const MOBase::ScriptExtender& extender) override;
  std::optional<ScriptExtenderSetup::Layout>
  detectScriptExtender(std::shared_ptr<MOBase::IFileTree> tree,
                       const MOBase::ScriptExtender& extender) override;
  ScriptExtenderSetup::Choice
  askScriptExtender(QWidget* parent, const MOBase::ScriptExtender& extender,
                    const ScriptExtenderSetup::Layout& layout) override;
  QString copyScriptExtender(const QList<QPair<QString, QString>>& files,
                             const QDir& gameDir, const QString& prefix,
                             QStringList* removed) override;
  void showScriptExtenderSteps(QWidget* parent, const MOBase::ScriptExtender& extender,
                               const QDir& gameDir, const QStringList& fileNames,
                               const QString& problem) override;
  void recordScriptExtender(const QString& modPath, const QDir& gameDir,
                            const QStringList& fileNames) override;

private:
  OrganizerCore& m_Core;
  const PluginContainer* m_PluginContainer = nullptr;
};

#endif  // ORGANIZERINSTALLHOST_H

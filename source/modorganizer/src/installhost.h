// MO2 Revamped: what the installation manager asks of the rest of the program (the plugin
// container, the mod list, the settings, Nexus' file names, the categories, the windows),
// as one interface. OrganizerInstallHost implements it by forwarding to them; the tests of
// installationmanager.cpp implement it with a fake, so the manager compiles and runs
// without OrganizerCore or MainWindow.
#pragma once

#include "scriptextendersetup.h"

#include <QDir>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class Archive;
class QWidget;

namespace MOBase
{
class IPluginInstaller;
class ScriptExtender;
}  // namespace MOBase

class IInstallHost
{
public:
  // what the user chose when a mod of that name is installed already
  enum class OverwriteAction
  {
    None,
    Merge,
    Replace,
    Rename
  };

  struct OverwriteAnswer
  {
    OverwriteAction action = OverwriteAction::None;
    // whether to keep a backup of the installed mod
    bool backup = false;
  };

  virtual ~IInstallHost() = default;

  // the archive library's handler
  virtual std::unique_ptr<Archive> createArchive() = 0;

  // the installer plugins (in no order) and whether the user has one enabled
  virtual std::vector<MOBase::IPluginInstaller*> installers() const = 0;
  virtual bool isInstallerEnabled(MOBase::IPluginInstaller* installer) const = 0;

  // the setting "keep a backup when installing over a mod"
  virtual bool keepBackupOnInstall() const = 0;
  virtual void setKeepBackupOnInstall(bool keep) = 0;

  // Only map Nexus IDs from the current game's catalogue. A missing mapping
  // leaves the original ID available for a later sync.
  virtual std::optional<int> categoryFor(int nexusCategory, const QString& gameName) const = 0;

  // Nexus' names of files: "Name 541 2.3.8.1 2026-10-30T02-01Z luvfLW3w9.zip" (the
  // version is set when the name has that form) and the older "Name-541-1-2-3.zip"
  virtual void parseNexusFileName(const QString& fileName, QString& modName, int& modID,
                                  QString& version) const = 0;
  virtual void interpretNexusFileName(const QString& fileName, QString& modName,
                                      int& modID) const = 0;

  // the mod list: the archive an installed mod came from (none when there is no such
  // mod) and the repository to note for it
  virtual std::optional<QString> installationFileOf(const QString& modName) const = 0;
  virtual void setRepository(const QString& modName, const QString& repository) = 0;

  // the user
  // one line of text with what is wrong with it under the field (problem returns that,
  // or nothing); none when cancelled
  virtual std::optional<QString>
  askText(QWidget* parent, const QString& title, const QString& text,
          const QString& label, const QString& value, bool password,
          std::function<QString(const QString&)> problem) = 0;
  // the mod exists: merge, replace, install beside it or none (cancelled)
  virtual std::optional<OverwriteAnswer> askOverwrite(QWidget* parent,
                                                      const QString& modName,
                                                      bool backup) = 0;
  // a notice with one button
  virtual void notify(QWidget* parent, const QString& title, const QString& text) = 0;
  // sends the folders to the Recycle Bin; whether all of them went
  virtual bool moveToRecycleBin(const QStringList& paths, QWidget* parent) = 0;

  // the user's WinRAR: WinRAR.exe (empty when there is none), its version and whether it
  // is a patched one; extracts the archive into destination, showing a window the
  // user can cancel from (error is empty when they did; incomplete: some files may
  // be missing)
  virtual QString findWinRAR() = 0;
  virtual QString winrarVersion(const QString& winrar) = 0;
  virtual bool winrarPatched(const QString& winrar) = 0;
  virtual bool winrarExtract(QWidget* parent, const QString& winrar,
                             const QString& archivePath, const QString& destination,
                             QString& error, bool& incomplete) = 0;

  // the script extender of the managed game; null when there is no game or it has none
  virtual std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() = 0;
  virtual QString scriptExtenderName(const MOBase::ScriptExtender& extender) = 0;
  virtual QString scriptExtenderPrefix(const MOBase::ScriptExtender& extender) = 0;
  virtual QDir scriptExtenderDir(const MOBase::ScriptExtender& extender) = 0;
  // what an archive of the extender holds, when it is one
  virtual std::optional<ScriptExtenderSetup::Layout>
  detectScriptExtender(std::shared_ptr<MOBase::IFileTree> tree,
                       const MOBase::ScriptExtender& extender) = 0;
  virtual ScriptExtenderSetup::Choice
  askScriptExtender(QWidget* parent, const MOBase::ScriptExtender& extender,
                    const ScriptExtenderSetup::Layout& layout) = 0;
  // copies the files (file name, extracted path) into the game folder; the error for
  // people, empty when it worked
  virtual QString copyScriptExtender(const QList<QPair<QString, QString>>& files,
                                     const QDir& gameDir, const QString& prefix,
                                     QStringList* removed) = 0;
  virtual void showScriptExtenderSteps(QWidget* parent,
                                       const MOBase::ScriptExtender& extender,
                                       const QDir& gameDir, const QStringList& fileNames,
                                       const QString& problem) = 0;
  virtual void recordScriptExtender(const QString& modPath, const QDir& gameDir,
                                    const QStringList& fileNames) = 0;
};

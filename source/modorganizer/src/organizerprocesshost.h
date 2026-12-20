// MO2 Revamped: the process runner's host (processhost.h) for the running program:
// each call goes to OrganizerCore, the Wabbajack instance check or the borderless
// window setting that processrunner.cpp used to call itself.
#pragma once

#include "processhost.h"

class OrganizerCore;

class OrganizerProcessHost : public IProcessHost
{
public:
  explicit OrganizerProcessHost(OrganizerCore& core);

  Settings& settings() override;
  ExecutablesList* executablesList() override;
  Profile* currentProfile() const override;
  const MOBase::IPluginGame* managedGame() const override;
  GameFeatures& gameFeatures() const override;
  void waitForDirectoryRefresh() override;

  RootLaunch::Plan planRootLaunch(
      const QString& profileName, const QFileInfo& binary, const QString& arguments,
      const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries) override;
  RootCopy::Result deployRootCopies(const std::vector<RootCopy::File>& files) override;
  void restoreRootCopies() override;
  void beginRootRun() override;
  void endRootRun(HANDLE process) override;

  bool beforeRun(
      const QFileInfo& binary, const QDir& cwd, const QString& arguments,
      const QString& profileName, const QString& customOverwrite,
      const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries) override;
  void afterRun(const QFileInfo& binary, DWORD exitCode) override;

  void setLogLevel(MOBase::log::Levels level) override;
  bool confirmGameVersion(QWidget* parent, const QFileInfo& binary) override;
  bool prepareBorderless(const QFileInfo& binary) override;
  bool deploymentMarks(const QString& profileName, const QFileInfo& binary) override;
  bool beforeDeployedRun(const QFileInfo& binary, const QDir& cwd,
                         const QString& arguments) override;
  bool deployForRun(QWidget* parent, const QString& profileName,
                    const QFileInfo& binary) override;
  void deployedProcessStarted(HANDLE process) override;

private:
  OrganizerCore& m_core;
};

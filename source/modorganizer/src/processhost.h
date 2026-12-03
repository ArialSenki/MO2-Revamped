// MO2 Revamped: what the process runner asks of OrganizerCore (the profile, the
// settings, the executables, the Root launch plan, the plugins' before/after run
// hooks, the Wabbajack and borderless-window checks), as one interface.
// OrganizerProcessHost implements it by forwarding to OrganizerCore; the tests of
// processrunner.cpp implement it with a fake, so the runner compiles and runs
// without OrganizerCore.
#pragma once

#include "rootcopy.h"
#include "rootlaunch.h"

#include <executableinfo.h>
#include <log.h>

#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QString>

#include <windows.h>

#include <vector>

class ExecutablesList;
class GameFeatures;
class Profile;
class Settings;
class QWidget;

namespace MOBase
{
class IPluginGame;
}

class IProcessHost
{
public:
  virtual ~IProcessHost() = default;

  virtual Settings& settings()                           = 0;
  virtual ExecutablesList* executablesList()             = 0;
  virtual Profile* currentProfile() const                = 0;
  virtual const MOBase::IPluginGame* managedGame() const = 0;
  virtual GameFeatures& gameFeatures() const             = 0;

  // runs events until a directory refresh in progress has finished
  virtual void waitForDirectoryRefresh() = 0;

  virtual RootLaunch::Plan planRootLaunch(
      const QString& profileName, const QFileInfo& binary, const QString& arguments,
      const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries) = 0;
  virtual RootCopy::Result
  deployRootCopies(const std::vector<RootCopy::File>& files) = 0;
  virtual void restoreRootCopies()                           = 0;
  virtual void beginRootRun()                                = 0;
  virtual void endRootRun(HANDLE process)                    = 0;

  // saves the profile, sets up usvfs, notifies plugins; false when a plugin
  // doesn't want the program to run
  virtual bool
  beforeRun(const QFileInfo& binary, const QDir& cwd, const QString& arguments,
            const QString& profileName, const QString& customOverwrite,
            const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries) = 0;
  virtual void afterRun(const QFileInfo& binary, DWORD exitCode)                = 0;

  virtual void setLogLevel(MOBase::log::Levels level) = 0;

  // an instance made from a Wabbajack list, with the game updated since: false
  // when the user cancels the start
  virtual bool confirmGameVersion(QWidget* parent, const QFileInfo& binary) = 0;

  // the display settings of the Run menu's borderless window; true when the
  // game's window has to lose its border once it shows
  virtual bool prepareBorderless(const QFileInfo& binary) = 0;

  // MO2 Revamped: a real deployment (deploymentapi.h): whether `binary` runs
  // without usvfs on the profile's files put in place; then the plugins are
  // told without setting up the VFS, the files are deployed (false: it failed,
  // was given back and the user told why) and the started process (or none) is
  // handed over to be waited for before everything goes back. Not virtual-pure:
  // a host without deployments runs everything through the VFS
  virtual bool deploymentMarks(const QString&, const QFileInfo&) { return false; }
  virtual bool beforeDeployedRun(const QFileInfo&, const QDir&, const QString&)
  {
    return false;
  }
  virtual bool deployForRun(QWidget*, const QString&, const QFileInfo&) { return false; }
  virtual void deployedProcessStarted(HANDLE) {}
};

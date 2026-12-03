#include "organizerprocesshost.h"

#include "borderlesswindow.h"
#include "organizercore.h"
#include "processrunner.h"
#include "wabbajackinstance.h"

OrganizerProcessHost::OrganizerProcessHost(OrganizerCore& core) : m_core(core) {}

Settings& OrganizerProcessHost::settings()
{
  return m_core.settings();
}

ExecutablesList* OrganizerProcessHost::executablesList()
{
  return m_core.executablesList();
}

Profile* OrganizerProcessHost::currentProfile() const
{
  return m_core.currentProfile();
}

const MOBase::IPluginGame* OrganizerProcessHost::managedGame() const
{
  return m_core.managedGame();
}

GameFeatures& OrganizerProcessHost::gameFeatures() const
{
  return m_core.gameFeatures();
}

void OrganizerProcessHost::waitForDirectoryRefresh()
{
  m_core.waitForDirectoryRefresh();
}

RootLaunch::Plan OrganizerProcessHost::planRootLaunch(
    const QString& profileName, const QFileInfo& binary, const QString& arguments,
    const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries)
{
  return m_core.planRootLaunch(profileName, binary, arguments, forcedLibraries);
}

RootCopy::Result
OrganizerProcessHost::deployRootCopies(const std::vector<RootCopy::File>& files)
{
  return m_core.deployRootCopies(files);
}

void OrganizerProcessHost::restoreRootCopies()
{
  m_core.restoreRootCopies();
}

void OrganizerProcessHost::beginRootRun()
{
  m_core.beginRootRun();
}

void OrganizerProcessHost::endRootRun(HANDLE process)
{
  m_core.endRootRun(process);
}

bool OrganizerProcessHost::beforeRun(
    const QFileInfo& binary, const QDir& cwd, const QString& arguments,
    const QString& profileName, const QString& customOverwrite,
    const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries)
{
  return m_core.beforeRun(binary, cwd, arguments, profileName, customOverwrite,
                          forcedLibraries);
}

void OrganizerProcessHost::afterRun(const QFileInfo& binary, DWORD exitCode)
{
  m_core.afterRun(binary, exitCode);
}

void OrganizerProcessHost::setLogLevel(MOBase::log::Levels level)
{
  m_core.setLogLevel(level);
}

bool OrganizerProcessHost::confirmGameVersion(QWidget* parent, const QFileInfo& binary)
{
  return Wabbajack::confirmGameVersion(parent, m_core, binary);
}

bool OrganizerProcessHost::prepareBorderless(const QFileInfo& binary)
{
  return BorderlessWindow::prepareLaunch(m_core, binary);
}

bool OrganizerProcessHost::deploymentMarks(const QString& profileName,
                                           const QFileInfo& binary)
{
  return m_core.deploymentMarks(profileName, binary);
}

bool OrganizerProcessHost::beforeDeployedRun(const QFileInfo& binary, const QDir& cwd,
                                             const QString& arguments)
{
  return m_core.beforeDeployedRun(binary, cwd, arguments);
}

bool OrganizerProcessHost::deployForRun(QWidget* parent, const QString& profileName,
                                        const QFileInfo& binary)
{
  return m_core.deployForRun(parent, profileName, binary);
}

void OrganizerProcessHost::deployedProcessStarted(HANDLE process)
{
  m_core.deployedProcessStarted(process);
}

// the runner of the running program: its host forwards to OrganizerCore
ProcessRunner::ProcessRunner(OrganizerCore& core, IUserInterface* ui)
    : ProcessRunner(std::make_unique<OrganizerProcessHost>(core), ui)
{}

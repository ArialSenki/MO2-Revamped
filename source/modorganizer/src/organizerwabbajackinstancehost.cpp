#include "organizerwabbajackinstancehost.h"

#include "organizercore.h"
#include "profile.h"
#include "settings.h"
#include "wabbajackinstance.h"

#include <log.h>
#include <utility.h>

#include <QDesktopServices>
#include <QDir>

#include <Windows.h>
#include <shellapi.h>

using namespace MOBase;

OrganizerWabbajackInstanceHost::OrganizerWabbajackInstanceHost(OrganizerCore& core)
    : m_core(core)
{}

QString OrganizerWabbajackInstanceHost::settingsFile() const
{
  return m_core.settings().filename();
}

QString OrganizerWabbajackInstanceHost::baseFolder() const
{
  return m_core.settings().paths().base();
}

QString OrganizerWabbajackInstanceHost::modsFolder() const
{
  return m_core.settings().paths().mods();
}

const IPluginGame* OrganizerWabbajackInstanceHost::managedGame() const
{
  return m_core.managedGame();
}

std::vector<std::tuple<QString, QString, int>>
OrganizerWabbajackInstanceHost::activeMods() const
{
  Profile* profile = m_core.currentProfile();
  if (profile == nullptr) {
    return {};
  }
  return profile->getActiveMods();
}

void OrganizerWabbajackInstanceHost::openUrl(const QUrl& url)
{
  QDesktopServices::openUrl(url);
}

void OrganizerWabbajackInstanceHost::explore(const QString& folder)
{
  shell::Explore(QDir(folder));
}

bool OrganizerWabbajackInstanceHost::startProgram(const QString& program,
                                                  const QString& folder)
{
  const std::wstring file = QDir::toNativeSeparators(program).toStdWString();
  const std::wstring dir  = QDir::toNativeSeparators(folder).toStdWString();
  SHELLEXECUTEINFOW info{};
  info.cbSize      = sizeof(info);
  info.fMask       = SEE_MASK_NOASYNC;
  info.lpVerb      = L"open";
  info.lpFile      = file.c_str();
  info.lpDirectory = dir.c_str();
  info.nShow       = SW_SHOWNORMAL;
  const bool ok    = ShellExecuteExW(&info) != FALSE;
  if (ok) {
    log::info("wabbajack: started {} in {}", program, folder);
  } else {
    log::warn("wabbajack: {} couldn't be started ({})", program, GetLastError());
  }
  return ok;
}

// ---- the functions the program calls, with its own core --------------------------

namespace Wabbajack
{

void showListNotice(QWidget* parent, OrganizerCore& core)
{
  OrganizerWabbajackInstanceHost host(core);
  showListNotice(parent, host);
}

bool confirmGameVersion(QWidget* parent, OrganizerCore& core, const QFileInfo& binary)
{
  OrganizerWabbajackInstanceHost host(core);
  return confirmGameVersion(parent, host, binary);
}

bool hasManualSteps(OrganizerCore& core)
{
  OrganizerWabbajackInstanceHost host(core);
  return hasManualSteps(host);
}

void showManualSteps(QWidget* parent, OrganizerCore& core)
{
  OrganizerWabbajackInstanceHost host(core);
  showManualSteps(parent, host);
}

int manualFilesReminder(OrganizerCore& core)
{
  OrganizerWabbajackInstanceHost host(core);
  return manualFilesReminder(host);
}

QString manualFilesDescription(OrganizerCore& core)
{
  OrganizerWabbajackInstanceHost host(core);
  return manualFilesDescription(host);
}

}  // namespace Wabbajack

#include "organizermodlisthost.h"

#include "fluentdialogs.h"
#include "installationmanager.h"
#include "messagedialog.h"
#include "modinfo.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "profile.h"
#include "scriptextendersetup.h"
#include "settings.h"
#include "texteditor.h"
#include <iplugingame.h>
#include <report.h>
#include <scriptextender.h>

#include <QApplication>
#include <QCheckBox>
#include <QMessageBox>
#include <QPushButton>

using namespace MOBase;

// the strings below were the mod list's: they keep its translations
static QString tr(const char* text)
{
  return QCoreApplication::translate("ModList", text);
}

// the drop of the mod list and its proxies, from OrganizerCore and the settings
ModListDropInfo::ModListDropInfo(const QMimeData* mimeData, OrganizerCore& core)
    : ModListDropInfo(mimeData,
                      Environment{[&core] {
                                    return core.installationManager()
                                        ->getSupportedExtensions();
                                  },
                                  [] {
                                    return Settings::instance().paths().mods();
                                  },
                                  [] {
                                    return Settings::instance().paths().overwrite();
                                  },
                                  [] {
                                    return ModInfo::getOverwrite()->name();
                                  }})
{}

OrganizerModListHost::OrganizerModListHost(OrganizerCore& core) : m_Core(core) {}

void OrganizerModListHost::setProfile(Profile* profile)
{
  m_Profile = profile;
}

void OrganizerModListHost::setPluginContainer(PluginContainer* pluginContainer)
{
  m_PluginContainer = pluginContainer;
}

bool OrganizerModListHost::hasProfile() const
{
  return m_Profile != nullptr;
}

bool OrganizerModListHost::modEnabled(unsigned int modIndex) const
{
  return m_Profile->modEnabled(modIndex);
}

int OrganizerModListHost::modPriority(unsigned int modIndex) const
{
  return m_Profile->getModPriority(modIndex);
}

bool OrganizerModListHost::setModPriority(unsigned int modIndex, int& priority)
{
  return m_Profile->setModPriority(modIndex, priority);
}

void OrganizerModListHost::setModEnabled(unsigned int modIndex, bool enabled)
{
  m_Profile->setModEnabled(modIndex, enabled);
}

void OrganizerModListHost::setModsEnabled(const QList<unsigned int>& toEnable,
                                          const QList<unsigned int>& toDisable)
{
  m_Profile->setModsEnabled(toEnable, toDisable);
}

void OrganizerModListHost::cancelModlistWrite()
{
  m_Profile->cancelModlistWrite();
}

void OrganizerModListHost::writeModlist()
{
  m_Profile->writeModlist();
}

bool OrganizerModListHost::writeModlistNow(bool onlyIfPending)
{
  return m_Profile->writeModlistNow(onlyIfPending);
}

void OrganizerModListHost::refreshModStatus()
{
  m_Profile->refreshModStatus();
}

void OrganizerModListHost::modStatusChanged(const QList<unsigned int>& modIndices)
{
  emit m_Profile->modStatusChanged(modIndices);
}

std::optional<std::map<int, unsigned int>>
OrganizerModListHost::modsByPriority(MOBase::IProfile* profile) const
{
  Profile* mo2Profile = profile == nullptr ? m_Core.currentProfile()
                                           : static_cast<Profile*>(profile);
  if (mo2Profile == nullptr) {
    return std::nullopt;
  }
  return mo2Profile->getAllIndexesByPriority();
}

QStringList OrganizerModListHost::secondaryDataFolders() const
{
  const auto* game = qApp->property("managed_game").value<IPluginGame*>();
  if (game != nullptr) {
    return game->secondaryDataDirectories().keys();
  }
  return {};
}

std::optional<QString> OrganizerModListHost::gameNameOf(const QString& shortName) const
{
  if (m_PluginContainer != nullptr) {
    for (auto game : m_PluginContainer->plugins<IPluginGame>()) {
      if (game->gameShortName().compare(shortName, Qt::CaseInsensitive) == 0)
        return game->gameName();
    }
  }
  return std::nullopt;
}

std::vector<std::pair<QString, QString>> OrganizerModListHost::modContents() const
{
  std::vector<std::pair<QString, QString>> result;
  m_Core.modDataContents().forEachContent([&result](auto const& content) {
    result.emplace_back(content.icon(), content.name());
  });
  return result;
}

QStringList OrganizerModListHost::scriptExtenderFiles(const QString& modPath) const
{
  const auto extender = m_Core.gameFeatures().gameFeature<ScriptExtender>();
  if (extender == nullptr) {
    return {};
  }
  return ScriptExtenderSetup::recordedFiles(modPath, *extender);
}

QStringList OrganizerModListHost::removeScriptExtenderFiles(const QStringList& files)
{
  return ScriptExtenderSetup::removeFiles(files);
}

bool OrganizerModListHost::separatorScrollbarColors() const
{
  return Settings::instance().colors().colorSeparatorScrollbar();
}

ModListDropInfo::Environment OrganizerModListHost::dropEnvironment() const
{
  return ModListDropInfo::Environment{[this] {
                       return m_Core.installationManager()->getSupportedExtensions();
                     },
                     [] {
                       return Settings::instance().paths().mods();
                     },
                     [] {
                       return Settings::instance().paths().overwrite();
                     },
                     [] {
                       return ModInfo::getOverwrite()->name();
                     }};
}

QString OrganizerModListHost::notesHtml(const QString& notes) const
{
  return offlineNotesHtml(notes);
}

void OrganizerModListHost::showMessage(const QString& message)
{
  MessageDialog::showMessage(message, nullptr, true);
}

void OrganizerModListHost::reportError(const QString& message)
{
  MOBase::reportError(message);
}

bool OrganizerModListHost::askRemoveScriptExtenderFiles(const QString& displayName,
                                                        const QStringList& fileNames)
{
  return QMessageBox::question(
             qApp->activeWindow(), tr("Remove"),
             tr("MO2 copied the loader and DLLs of \"%1\" into the game folder: %2. "
                "Send them to the Recycle Bin too?")
                 .arg(displayName, fileNames.join(QStringLiteral(", "))),
             QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
}

std::optional<bool>
OrganizerModListHost::askRemoveWithScriptExtender(const QString& displayName,
                                                  const QStringList& fileNames)
{
  FluentContentDialog confirm(
      qApp->activeWindow(), QStringLiteral("RemoveScriptExtenderDialog"),
      tr("Remove \"%1\"?").arg(displayName),
      tr("MO2 copied this mod's loader and DLLs into the game folder: %1.")
          .arg(fileNames.join(QStringLiteral(", "))));
  auto* alsoGame =
      new QCheckBox(tr("Also send those files to the Recycle Bin"), &confirm);
  alsoGame->setObjectName(QStringLiteral("removeScriptExtenderFiles"));
  alsoGame->setChecked(true);
  confirm.body()->addWidget(alsoGame);
  auto* remove = confirm.addButton(tr("Remove"), true);
  auto* cancel = confirm.addButton(tr("Cancel"));
  QObject::connect(remove, &QPushButton::clicked, &confirm, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &confirm, &QDialog::reject);
  confirm.askFirst(cancel);
  ScriptExtenderSetup::fitHeight(confirm, 480);
  if (confirm.exec() != QDialog::Accepted) {
    return std::nullopt;
  }
  return alsoGame->isChecked();
}

bool OrganizerModListHost::askRemove(const QString& displayName, bool single)
{
  if (single && m_Core.settings().instanceValue(
          QStringLiteral("Settings/recycleWithoutAsking"), {}).toBool()) {
    return true;
  }
  QMessageBox confirmBox(QMessageBox::Question, tr("Confirm"),
                         tr("Remove \"%1\"? Its folder goes to the Recycle Bin.")
                             .arg(displayName),
                         QMessageBox::Yes | QMessageBox::No);
  confirmBox.setDefaultButton(QMessageBox::No);
  return confirmBox.exec() == QMessageBox::Yes;
}

void OrganizerModListHost::warnScriptExtenderFilesKept(const QStringList& failed)
{
  QMessageBox::warning(qApp->activeWindow(), tr("Remove"),
                       tr("These files couldn't be removed from the game "
                          "folder; close the game and remove them by hand:\n\n%1")
                           .arg(failed.join(QLatin1Char('\n'))));
}

MOShared::ShellRemoveResult OrganizerModListHost::removeFolders(const QStringList& paths)
{
  return MOShared::shellRemove(paths, true, QApplication::activeWindow());
}

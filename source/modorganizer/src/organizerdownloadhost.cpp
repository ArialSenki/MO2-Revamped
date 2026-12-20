#include "organizerdownloadhost.h"

#include "downloadlogic.h"
#include "installationmanager.h"
#include "iplugingame.h"
#include "messagedialog.h"
#include "modinfo.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "selectiondialog.h"
#include "settings.h"
#include <utility.h>

#include <QApplication>
#include <QDir>
#include <QInputDialog>

#include <limits>

// the file categories downloadlogic.cpp tells apart are Nexus' own
static_assert(DownloadLogic::FileRemoved == NexusInterface::REMOVED &&
                  DownloadLogic::FileArchived == NexusInterface::ARCHIVED,
              "DownloadLogic's file categories are Nexus' REMOVED and ARCHIVED");

OrganizerDownloadHost::OrganizerDownloadHost(OrganizerCore& core) : m_Core(core) {}

QString OrganizerDownloadHost::userAgent()
{
  return NexusInterface::instance().getAccessManager()->userAgent();
}

QNetworkReply* OrganizerDownloadHost::get(const QNetworkRequest& request)
{
  return NexusInterface::instance().getAccessManager()->get(request);
}

int OrganizerDownloadHost::requestDescription(QString gameName, int modID,
                                              QObject* receiver, QVariant userData)
{
  return NexusInterface::instance().requestDescription(gameName, modID, receiver, userData,
                                                       QString());
}

int OrganizerDownloadHost::requestFiles(QString gameName, int modID, QObject* receiver,
                                        QVariant userData)
{
  return NexusInterface::instance().requestFiles(gameName, modID, receiver, userData,
                                                 QString());
}

int OrganizerDownloadHost::requestFileInfo(QString gameName, int modID, int fileID,
                                           QObject* receiver, QVariant userData)
{
  return NexusInterface::instance().requestFileInfo(gameName, modID, fileID, receiver,
                                                    userData, "");
}

int OrganizerDownloadHost::requestDownloadURL(QString gameName, int modID, int fileID,
                                              QObject* receiver, QVariant userData)
{
  return NexusInterface::instance().requestDownloadURL(gameName, modID, fileID, receiver,
                                                       userData, QString());
}

int OrganizerDownloadHost::requestInfoFromMd5(QString gameName, QByteArray& hash,
                                              QObject* receiver, QVariant userData)
{
  return NexusInterface::instance().requestInfoFromMd5(gameName, hash, receiver, userData,
                                                       QString());
}

std::vector<std::pair<QString, QString>>
OrganizerDownloadHost::gameChoices(const MOBase::IPluginGame* managed)
{
  return NexusInterface::instance().getGameChoices(managed);
}

QString OrganizerDownloadHost::modURL(int modID, const QString& gameName) const
{
  return NexusInterface::instance().getModURL(modID, gameName);
}

void OrganizerDownloadHost::modIDFromFileName(const QString& fileName, int& modID) const
{
  QString ignore;
  NexusInterface::interpretNexusFileName(fileName, ignore, modID, true);
}

void OrganizerDownloadHost::setPluginContainer(PluginContainer* pluginContainer)
{
  NexusInterface::instance().setPluginContainer(pluginContainer);
}

MOBase::IPluginGame* OrganizerDownloadHost::game(const QString& name) const
{
  return m_Core.getGame(name);
}

std::vector<MOBase::IPluginGame*> OrganizerDownloadHost::allGames() const
{
  return m_Core.pluginContainer().plugins<MOBase::IPluginGame>();
}

ServerList OrganizerDownloadHost::servers() const
{
  return m_Core.settings().network().servers();
}

QStringList OrganizerDownloadHost::supportedExtensions() const
{
  return m_Core.installationManager()->getSupportedExtensions();
}

void OrganizerDownloadHost::requestCollection(const QString& url)
{
  m_Core.requestCollection(url);
}

QHash<QString, QString> OrganizerDownloadHost::installedArchives() const
{
  QHash<QString, QString> installedBy;
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    const auto mod     = ModInfo::getByIndex(i);
    const QString file = mod->installationFile();
    if (!file.isEmpty() && QDir::isAbsolutePath(file)) {
      installedBy.insert(QDir::fromNativeSeparators(file).toCaseFolded(), mod->name());
    }
  }
  return installedBy;
}

std::optional<int> OrganizerDownloadHost::askModID(QWidget* parent)
{
  bool ok   = false;
  int modId = QInputDialog::getInt(parent, QObject::tr("Mod ID on Nexus"),
                                   QObject::tr("Mod ID:"), 1, 1,
                                   std::numeric_limits<int>::max(), 1, &ok);
  if (!ok) {
    return std::nullopt;
  }
  return modId;
}

std::optional<QVariant> OrganizerDownloadHost::choose(const QString& question,
                                                      const std::vector<Choice>& choices)
{
  SelectionDialog selection(question);
  for (const auto& choice : choices) {
    selection.addChoice(choice.text, choice.description, choice.data);
  }
  if (selection.exec() != QDialog::Accepted) {
    return std::nullopt;
  }
  return selection.getChoiceData();
}

void OrganizerDownloadHost::announce(const QString& text)
{
  MessageDialog::showMessage(text, QApplication::activeWindow(), false);
}

void OrganizerDownloadHost::open(const QString& path)
{
  MOBase::shell::Open(path);
}

void OrganizerDownloadHost::openUrl(const QUrl& url)
{
  MOBase::shell::Open(url);
}

void OrganizerDownloadHost::explore(const QString& path)
{
  MOBase::shell::Explore(path);
}

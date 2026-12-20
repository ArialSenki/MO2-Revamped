// MO2 Revamped: what the download manager asks of the rest of the program (OrganizerCore,
// NexusInterface, the windows), as one interface. OrganizerDownloadHost implements it by
// forwarding to them; the tests of downloadmanager.cpp implement it with a fake, so the
// manager compiles and runs without OrganizerCore or MainWindow.
#pragma once

#include "serverinfo.h"

#include <QByteArray>
#include <QHash>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>

#include <optional>
#include <utility>
#include <vector>

class QNetworkReply;
class QWidget;
class PluginContainer;

namespace MOBase
{
class IPluginGame;
}

class IDownloadHost
{
public:
  // a choice of the question "which one": the text, an explanation, what it stands for
  struct Choice
  {
    QString text;
    QString description;
    QVariant data;
  };

  virtual ~IDownloadHost() = default;

  // the network: the user agent of the requests and the request itself
  virtual QString userAgent() = 0;
  virtual QNetworkReply* get(const QNetworkRequest& request) = 0;

  // Nexus' API (the answers come back to the receiver's nxm...Available slots)
  virtual int requestDescription(QString gameName, int modID, QObject* receiver,
                                 QVariant userData) = 0;
  virtual int requestFiles(QString gameName, int modID, QObject* receiver,
                           QVariant userData) = 0;
  virtual int requestFileInfo(QString gameName, int modID, int fileID, QObject* receiver,
                              QVariant userData) = 0;
  virtual int requestDownloadURL(QString gameName, int modID, int fileID,
                                 QObject* receiver, QVariant userData) = 0;
  virtual int requestInfoFromMd5(QString gameName, QByteArray& hash, QObject* receiver,
                                 QVariant userData) = 0;
  // the games a file can be for: short name and display name
  virtual std::vector<std::pair<QString, QString>>
  gameChoices(const MOBase::IPluginGame* managed) = 0;
  // the Nexus page of a mod
  virtual QString modURL(int modID, const QString& gameName) const = 0;
  // the mod id a file name holds, when it does (modID is left when it doesn't)
  virtual void modIDFromFileName(const QString& fileName, int& modID) const = 0;
  virtual void setPluginContainer(PluginContainer* pluginContainer) = 0;

  // the program's state
  // the plugin of a game by its short name or Nexus name, or none
  virtual MOBase::IPluginGame* game(const QString& name) const = 0;
  // every game plugin there is
  virtual std::vector<MOBase::IPluginGame*> allGames() const = 0;
  virtual ServerList servers() const = 0;
  // the extensions of the archives that can be installed, without the dot ("7z", ...)
  virtual QStringList supportedExtensions() const = 0;
  // an nxm link of a collection: opens the collection window
  virtual void requestCollection(const QString& url) = 0;
  // the full path of every archive a mod was installed from, lower-cased and with
  // forward slashes, and the mod's name
  virtual QHash<QString, QString> installedArchives() const = 0;

  // the user
  // the Nexus id of a mod, asked for; none when cancelled
  virtual std::optional<int> askModID(QWidget* parent) = 0;
  // one of the choices; none when cancelled
  virtual std::optional<QVariant> choose(const QString& question,
                                         const std::vector<Choice>& choices) = 0;
  // a short message that goes away by itself
  virtual void announce(const QString& text) = 0;
  // opens a file or a link with what the system uses for it; shows a folder or a file in
  // the file explorer
  virtual void open(const QString& path) = 0;
  virtual void openUrl(const QUrl& url) = 0;
  virtual void explore(const QString& path) = 0;
};

// MO2 Revamped: the download manager's host (downloadhost.h) for the running program: each
// call goes to OrganizerCore, NexusInterface or the windows that used to be called from
// downloadmanager.cpp itself.
#ifndef ORGANIZERDOWNLOADHOST_H
#define ORGANIZERDOWNLOADHOST_H

#include "downloadhost.h"

class OrganizerCore;

class OrganizerDownloadHost : public IDownloadHost
{
public:
  explicit OrganizerDownloadHost(OrganizerCore& core);

  QString userAgent() override;
  QNetworkReply* get(const QNetworkRequest& request) override;

  int requestDescription(QString gameName, int modID, QObject* receiver,
                         QVariant userData) override;
  int requestFiles(QString gameName, int modID, QObject* receiver,
                   QVariant userData) override;
  int requestFileInfo(QString gameName, int modID, int fileID, QObject* receiver,
                      QVariant userData) override;
  int requestDownloadURL(QString gameName, int modID, int fileID, QObject* receiver,
                         QVariant userData) override;
  int requestInfoFromMd5(QString gameName, QByteArray& hash, QObject* receiver,
                         QVariant userData) override;
  std::vector<std::pair<QString, QString>>
  gameChoices(const MOBase::IPluginGame* managed) override;
  QString modURL(int modID, const QString& gameName) const override;
  void modIDFromFileName(const QString& fileName, int& modID) const override;
  void setPluginContainer(PluginContainer* pluginContainer) override;

  MOBase::IPluginGame* game(const QString& name) const override;
  std::vector<MOBase::IPluginGame*> allGames() const override;
  ServerList servers() const override;
  QStringList supportedExtensions() const override;
  void requestCollection(const QString& url) override;
  QHash<QString, QString> installedArchives() const override;

  std::optional<int> askModID(QWidget* parent) override;
  std::optional<QVariant> choose(const QString& question,
                                 const std::vector<Choice>& choices) override;
  void announce(const QString& text) override;
  void open(const QString& path) override;
  void openUrl(const QUrl& url) override;
  void explore(const QString& path) override;

private:
  OrganizerCore& m_Core;
};

#endif  // ORGANIZERDOWNLOADHOST_H

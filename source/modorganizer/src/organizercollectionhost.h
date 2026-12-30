// MO2 Revamped: the collection session's host (collectionhost.h) for the running program:
// each call goes to OrganizerCore, NexusInterface, the download and install managers, the
// categories, the instance manager or the windows that used to be called from
// collectionsession.cpp itself.
#pragma once

#include "collectionhost.h"

#include <QMetaObject>

#include <boost/signals2/connection.hpp>

#include <vector>

class OrganizerCore;

class OrganizerCollectionHost : public ICollectionHost
{
public:
  explicit OrganizerCollectionHost(OrganizerCore& core);
  ~OrganizerCollectionHost() override;

  void attach(CollectionSession* session) override;
  void detach() override;

  MOBase::IPluginGame* managedGame() const override;
  MOBase::IPluginGame* game(const QString& name) const override;
  std::vector<MOBase::IPluginGame*> allGames() const override;
  bool isBethesda() const override;
  std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() const override;
  QString version() const override;

  int requestGraphQL(const QString& query, const QJsonObject& variables) override;
  int requestApiPath(const QString& path) override;
  bool accountKnown() const override;
  bool offlineMode() const override;
  bool accountPremium() const override;
  QString userAgent() override;
  QNetworkReply* get(const QNetworkRequest& request) override;

  QString downloadOutputDirectory() const override;
  int downloadCount() const override;
  DownloadInfo download(int index) const override;
  std::vector<std::pair<int, int>> pendingDownloads() const override;
  void queueNxmDownload(const QString& url) override;

  bool installRunning() const override;
  QString installArchive(const QString& archive, const QString& modName,
                         const QStringList& approvedReplacements) override;
  bool cancelInstall() override;
  std::optional<CreatedMod> createMod(const QString& name,
                                      const QStringList& approvedReplacements,
                                      bool finishReplace) override;
  void finishCreatedMod(bool filled) override;
  void refresh() override;
  void refreshInstalledMod(const QString& name) override;
  void setDirectoryRefreshDeferred(bool deferred) override;
  void onNextRefresh(std::function<void()> func) override;

  std::vector<ModRow> modRows() const override;
  bool modExists(const QString& name) const override;
  QString modPath(const QString& name) const override;
  int modPriority(const QString& name) const override;
  void setModVersion(const QString& name, const QString& version) override;
  void setModCategory(const QString& name, int category) override;
  int modPrimaryCategory(const QString& name) const override;
  void setModActive(const QString& name, bool active) override;
  void setModsActive(const QStringList& names, bool active) override;
  void removeMods(const QStringList& names) override;
  void moveModsToEnd(const QStringList& names) override;
  void writeModlistNow() override;

  QString currentProfileName() const override;
  bool createProfile(const QString& name, QString* problem) override;
  bool profileLocalSettings() const override;
  void enableProfileLocalSettings() override;
  QString profilePath() const override;
  QString profileIniPath(const QString& iniName) const override;

  bool pluginMissing(const QString& name) const override;
  void setPluginEnabled(const QString& name, bool enabled) override;
  QStringList pluginNames() const override;
  int pluginPriority(const QString& name) const override;
  bool pluginIsMaster(const QString& name) const override;
  void setPluginOrder(const QStringList& order) override;
  void savePluginList() override;

  int categoryOfNexus(int nexusId) const override;
  // Positive ID for a unique name, 0 if absent, -1 if ambiguous.
  int categoryByName(const QString& name) const override;
  int addCategory(const QString& name, const QString& nexusName, int nexusId) override;
  QString categoryName(int id) const override;

  bool canChangeInstance() const override;
  QString instancePath(const QString& name) const override;
  QStringList globalInstancePaths() const override;
  QString globalInstancesRootPath() const override;
  InstanceResult createInstance(const QString& name, NewInstance& created,
                                QStringList& log) override;
  QDir instanceDir() const override;
  bool themeChoiceCompleted() const override;
  std::optional<QString> styleName() const override;
  bool restartInto(const NewInstance& created) override;

  void warn(const QString& title, const QString& text) override;
  void inform(const QString& title, const QString& text) override;
  bool confirm(const QString& title, const QString& text) override;
  Answer askYesNoCancel(const QString& title, const QString& text) override;
  bool confirmRestart(const QString& title, const QString& text) override;
  ExistingChoice askExisting(const QStringList& names, int count) override;
  DeletedChoice askDeleted(const QStringList& names, int count) override;
  bool confirmLowSpace(const QStringList& lines) override;
  bool confirmIssues(const QStringList& issues) override;
  void status(const QString& text) override;
  void beep() override;
  void openUrl(const QUrl& url) override;

private:
  OrganizerCore& m_Core;
  std::vector<QMetaObject::Connection> m_Connections;
  std::vector<boost::signals2::connection> m_BoostConnections;
};

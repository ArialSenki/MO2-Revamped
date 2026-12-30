// MO2 Revamped: the fakes of collectionsession_test (not shipped): a store of settings and
// folders in a temp folder, a game with folders the test makes, and a host
// (collectionhost.h) that keeps a mod list, a download list and the answers of Nexus in
// memory and everything the session asked of it, and answers the user's questions from queues.
#pragma once

#include "collectionhost.h"
#include "collectionsession.h"
#include "downloadtest_net.h"
#include "testkit.h"

#include <scriptextender.h>

#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>

#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <stdexcept>

namespace coltest
{
// ---- the store

class FakeStore : public ICollectionStore
{
public:
  QString base, downloads, mods, profiles;
  std::map<QString, QVariant> instance;
  std::map<QString, QVariant> global;

  QString basePath() const override { return base; }
  QString downloadsPath() const override { return downloads; }
  QString modsPath() const override { return mods; }
  QString profilesPath() const override { return profiles; }

  QVariant instanceValue(const QString& iniKey, const QString& globalKey) override
  {
    const auto it = instance.find(iniKey);
    if (it != instance.end()) {
      return it->second;
    }
    const auto g = global.find(globalKey);
    return g != global.end() ? g->second : QVariant();
  }
  void setInstanceValue(const QString& iniKey, const QVariant& value) override
  {
    instance[iniKey] = value;
  }
  QVariant globalValue(const QString& key, const QVariant& fallback) override
  {
    const auto it = global.find(key);
    return it != global.end() ? it->second : fallback;
  }
  void setGlobalValue(const QString& key, const QVariant& value) override
  {
    global[key] = value;
  }

  // an empty instance in a folder of its own
  void reset(const QString& root)
  {
    base      = root;
    downloads = root + "/downloads";
    mods      = root + "/mods";
    profiles  = root + "/profiles";
    instance.clear();
    global.clear();
    QDir().mkpath(downloads);
    QDir().mkpath(mods);
    QDir().mkpath(profiles);
  }
};

inline FakeStore& store()
{
  static FakeStore s;
  return s;
}

// ---- the game

class Game : public dltest::FakeGame
{
public:
  QString gameDir, dataDir, version;
  QStringList inis, primary, dlc, cc, sources;
  bool versionThrows = false;

  Game(QString shortName, QString nexusName, QString display, QStringList valid = {})
      : dltest::FakeGame(std::move(shortName), std::move(nexusName), std::move(display),
                         std::move(valid))
  {}

  QDir gameDirectory() const override { return QDir(gameDir); }
  QDir dataDirectory() const override { return QDir(dataDir); }
  QString gameVersion() const override
  {
    if (versionThrows) {
      throw std::runtime_error("no version");
    }
    return version;
  }
  QStringList iniFiles() const override { return inis; }
  QStringList primaryPlugins() const override { return primary; }
  QStringList primarySources() const override { return sources; }
  QStringList DLCPlugins() const override { return dlc; }
  QStringList CCPlugins() const override { return cc; }
};

class Extender : public MOBase::ScriptExtender
{
public:
  QString loader = "skse64_loader.exe";
  bool installed = false;
  QString BinaryName() const override { return "skse64"; }
  QString PluginPath() const override { return "skse/plugins"; }
  QString loaderName() const override { return loader; }
  QString loaderPath() const override { return "x/" + loader; }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return installed; }
  QString getExtenderVersion() const override { return "2.2.6"; }
  WORD getArch() const override { return 0; }
};

// ---- the host

class FakeHost : public ICollectionHost
{
public:
  using Answer         = ICollectionHost::Answer;
  using ExistingChoice = ICollectionHost::ExistingChoice;

  struct Request
  {
    QString kind;  // "graphql" or "api"
    QString query;
    QJsonObject variables;
    int id = 0;
  };
  struct FMod
  {
    QString name, path, version;
    int category = 0, primaryCategory = 0;
    bool regular = true, separator = false, automatic = false, active = false;
  };
  struct CreateCall
  {
    QString name;
    QStringList approved;
    bool finishReplace = false;
  };
  struct InstallCall
  {
    QString archive, modName;
    QStringList approved;
  };

  CollectionSession* session = nullptr;

  // the game
  Game* managed = nullptr;
  std::map<QString, Game*> games;  // by short and Nexus name, lower case
  bool bethesda = false;
  std::shared_ptr<const MOBase::ScriptExtender> extender;
  QString appVersion = "3.0.0";

  // Nexus
  std::vector<Request> requests;
  int nextId         = 10;
  bool refuseRequests = false;
  bool known         = true;
  bool premium       = true;
  bool offline       = false;
  QString agent      = "coltest-agent";
  std::deque<QNetworkReply*> replies;
  std::vector<QUrl> getUrls;
  QNetworkRequest lastRequest;
  QNetworkAccessManager nam;

  // the downloads
  QString outputDir;
  std::vector<DownloadInfo> downloads;
  std::vector<std::pair<int, int>> pending;
  std::vector<QString> queued;
  std::function<void(const QString&)> onQueue;

  // installs
  bool running = false;
  std::vector<InstallCall> installs;
  // what an install does (default: makes the folder and returns the name)
  std::function<QString(const InstallCall&)> installScript;
  std::vector<CreateCall> creates;
  std::set<QString> failCreate;
  std::set<QString> existingMods;  // made as if their folders were there already
  std::map<QString, QString> createPath;  // where a mod is made, when not in the mods folder
  bool throwRefresh = false, throwMove = false, throwSave = false;
  std::vector<bool> finished;
  std::vector<QString> refreshedMods;
  int refreshes = 0;
  std::vector<bool> deferred;
  std::vector<std::function<void()>> nextRefresh;
  bool refreshNow = false;

  // mods and profiles
  std::vector<FMod> mods;
  QString profile = "Default";
  std::vector<std::pair<QString, bool>> activeCalls;
  std::vector<QStringList> removed;
  std::vector<QStringList> moved;
  int modlistWrites = 0;
  QString profileDir;
  bool localSettings = false;
  int localSettingsEnabled = 0;
  std::map<QString, QString> iniPaths;  // by ini name; the profile's own folder otherwise
  std::vector<QString> createdProfiles;
  QString createProfileProblem;

  // plugins
  struct FPlugin
  {
    QString name;
    bool missing = false, enabled = false, master = false;
    int priority = 0;
  };
  std::vector<FPlugin> plugins;
  QStringList pluginOrder;
  int pluginSaves = 0;

  // categories
  struct FCategory
  {
    int id;
    QString name;
    int nexusId = 0;
  };
  std::vector<FCategory> categories;
  int nextCategory = 100;

  // instances
  bool canChange = true;
  QStringList globalInstances;
  QString instancesRoot;
  InstanceResult instanceResult = InstanceResult::Created;
  NewInstance newInstance;
  QStringList instanceLog;
  QString newInstanceName;
  QDir settledDir;
  bool themeDone = false;
  std::optional<QString> style;
  bool restarts = true;
  int restartCalls = 0;
  std::function<void(const QString&)> onCreateInstance;

  // the user
  std::deque<bool> confirms;
  std::deque<Answer> yesNoCancels;
  std::deque<bool> restartAnswers;
  std::deque<ExistingChoice> existing;
  std::deque<ICollectionHost::DeletedChoice> deleted;
  std::vector<QStringList> deletedAsked;
  std::deque<bool> lowSpace;
  std::deque<bool> issuesAnswers;
  std::vector<QString> warned, informed, confirmed, notices, urls, asked;
  std::vector<QStringList> existingAsked, lowSpaceShown, issuesShown;
  int beeps = 0;

  FakeHost() { outputDir = store().downloads; }

  void addGame(Game* g)
  {
    games[g->m_short.toLower()] = g;
    if (!g->m_nexus.isEmpty()) {
      games[g->m_nexus.toLower()] = g;
    }
  }

  // ---- the session's notices

  void attach(CollectionSession* s) override { session = s; }
  void detach() override { session = nullptr; }

  // ---- the game

  MOBase::IPluginGame* managedGame() const override { return managed; }
  MOBase::IPluginGame* game(const QString& name) const override
  {
    const auto it = games.find(name.toLower());
    return it == games.end() ? nullptr : it->second;
  }
  std::vector<MOBase::IPluginGame*> allGames() const override
  {
    std::vector<MOBase::IPluginGame*> all;
    for (const auto& [name, g] : games) {
      if (std::find(all.begin(), all.end(), g) == all.end()) {
        all.push_back(g);
      }
    }
    all.push_back(nullptr);  // a plugin slot without a plugin is skipped
    return all;
  }
  bool isBethesda() const override { return bethesda; }
  std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() const override
  {
    return extender;
  }
  QString version() const override { return appVersion; }

  // ---- Nexus

  int record(const QString& kind, const QString& query, const QJsonObject& vars)
  {
    if (refuseRequests) {
      return -1;
    }
    Request r;
    r.kind      = kind;
    r.query     = query;
    r.variables = vars;
    r.id        = nextId++;
    requests.push_back(r);
    return r.id;
  }
  int requestGraphQL(const QString& query, const QJsonObject& variables) override
  {
    return record("graphql", query, variables);
  }
  int requestApiPath(const QString& path) override { return record("api", path, {}); }
  bool accountKnown() const override { return known; }
  bool accountPremium() const override { return premium; }
  bool offlineMode() const override { return offline; }
  QString userAgent() override { return agent; }
  QNetworkReply* get(const QNetworkRequest& request) override
  {
    getUrls.push_back(request.url());
    lastRequest = request;
    if (!replies.empty()) {
      QNetworkReply* r = replies.front();
      replies.pop_front();
      return r;
    }
    return nam.get(request);
  }

  const Request* lastRequestOf(const QString& kind) const
  {
    for (auto it = requests.rbegin(); it != requests.rend(); ++it) {
      if (it->kind == kind) {
        return &*it;
      }
    }
    return nullptr;
  }

  // ---- downloads

  QString downloadOutputDirectory() const override { return outputDir; }
  int downloadCount() const override { return static_cast<int>(downloads.size()); }
  DownloadInfo download(int index) const override { return downloads[index]; }
  std::vector<std::pair<int, int>> pendingDownloads() const override { return pending; }
  void queueNxmDownload(const QString& url) override
  {
    queued.push_back(url);
    if (onQueue) {
      onQueue(url);
    }
  }

  // ---- installs

  std::function<void()> onInstallRunning;
  QString throwSetActive;
  bool installRunning() const override
  {
    if (onInstallRunning) {
      onInstallRunning();
    }
    return running;
  }

  FMod* find(const QString& name)
  {
    for (auto& m : mods) {
      if (m.name.compare(name, Qt::CaseInsensitive) == 0) {
        return &m;
      }
    }
    return nullptr;
  }
  const FMod* find(const QString& name) const
  {
    return const_cast<FakeHost*>(this)->find(name);
  }
  FMod& addMod(const QString& name, bool active = false)
  {
    FMod m;
    m.name    = name;
    m.path    = store().mods + "/" + name;
    m.active  = active;
    m.separator = name.endsWith("_separator");
    m.regular = !m.separator;
    QDir().mkpath(m.path);
    mods.push_back(m);
    return mods.back();
  }

  QString installArchive(const QString& archive, const QString& modName,
                         const QStringList& approved) override
  {
    InstallCall call{archive, modName, approved};
    installs.push_back(call);
    if (installScript) {
      return installScript(call);
    }
    if (!find(modName)) {
      addMod(modName);
    }
    kit::write(store().mods + "/" + modName + "/installed.txt", archive.toUtf8());
    return modName;
  }
  int cancels = 0;
  bool extracting = true;  // what cancelInstall() finds
  bool cancelInstall() override
  {
    ++cancels;
    return extracting;
  }
  std::optional<CreatedMod> createMod(const QString& name, const QStringList& approved,
                                      bool finishReplace) override
  {
    creates.push_back({name, approved, finishReplace});
    if (failCreate.count(name)) {
      return std::nullopt;
    }
    CreatedMod m;
    m.name  = name;
    m.path  = createPath.count(name) ? createPath[name] : store().mods + "/" + name;
    m.isNew = !QFileInfo::exists(m.path) && !existingMods.count(name);
    if (!createPath.count(name)) {
      QDir().mkpath(m.path);
    }
    if (!find(name)) {
      addMod(name);
    }
    return m;
  }
  void finishCreatedMod(bool filled) override
  {
    finished.push_back(filled);
  }
  std::function<void()> onRefresh;
  void refresh() override
  {
    ++refreshes;
    if (onRefresh) {
      onRefresh();
    }
    if (throwRefresh) {
      throw std::runtime_error("refresh broke");
    }
  }
  void refreshInstalledMod(const QString& name) override { refreshedMods.push_back(name); }
  void setDirectoryRefreshDeferred(bool d) override { deferred.push_back(d); }
  void onNextRefresh(std::function<void()> func) override
  {
    if (refreshNow) {
      func();
    } else {
      nextRefresh.push_back(std::move(func));
    }
  }
  void runRefreshCallbacks()
  {
    auto callbacks = std::move(nextRefresh);
    nextRefresh.clear();
    for (auto& f : callbacks) {
      f();
    }
  }

  // ---- mods

  std::vector<ModRow> modRows() const override
  {
    std::vector<ModRow> rows;
    for (size_t i = 0; i < mods.size(); ++i) {
      ModRow r;
      r.name              = mods[i].name;
      r.regular           = mods[i].regular;
      r.separator         = mods[i].separator;
      r.automaticPriority = mods[i].automatic;
      r.enabled           = mods[i].active;
      r.priority          = static_cast<int>(i);
      rows.push_back(r);
    }
    return rows;
  }
  bool modExists(const QString& name) const override { return find(name) != nullptr; }
  QString modPath(const QString& name) const override
  {
    const FMod* m = find(name);
    return m ? m->path : QString();
  }
  int modPriority(const QString& name) const override
  {
    for (size_t i = 0; i < mods.size(); ++i) {
      if (mods[i].name.compare(name, Qt::CaseInsensitive) == 0) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  void setModVersion(const QString& name, const QString& v) override
  {
    if (FMod* m = find(name)) {
      m->version = v;
    }
  }
  void setModCategory(const QString& name, int category) override
  {
    if (FMod* m = find(name)) {
      m->category        = category;
      m->primaryCategory = category;
    }
  }
  int modPrimaryCategory(const QString& name) const override
  {
    const FMod* m = find(name);
    return m ? m->primaryCategory : 0;
  }
  void setModActive(const QString& name, bool active) override
  {
    if (!throwSetActive.isEmpty() && name == throwSetActive) {
      throw std::runtime_error("cannot enable " + name.toStdString());
    }
    activeCalls.emplace_back(name, active);
    if (FMod* m = find(name)) {
      m->active = active;
    }
  }
  void setModsActive(const QStringList& names, bool active) override
  {
    for (const QString& n : names) {
      setModActive(n, active);
    }
  }
  void removeMods(const QStringList& names) override
  {
    removed.push_back(names);
    for (const QString& n : names) {
      mods.erase(std::remove_if(mods.begin(), mods.end(),
                                [&n](const FMod& m) {
                                  return m.name.compare(n, Qt::CaseInsensitive) == 0;
                                }),
                 mods.end());
    }
  }
  void moveModsToEnd(const QStringList& names) override
  {
    moved.push_back(names);
    if (throwMove) {
      throw std::runtime_error("move broke");
    }
    for (const QString& n : names) {
      const auto it = std::find_if(mods.begin(), mods.end(), [&n](const FMod& m) {
        return m.name.compare(n, Qt::CaseInsensitive) == 0;
      });
      if (it != mods.end()) {
        FMod m = *it;
        mods.erase(it);
        mods.push_back(m);
      }
    }
  }
  void writeModlistNow() override { ++modlistWrites; }

  // ---- profiles

  QString currentProfileName() const override { return profile; }
  bool createProfile(const QString& name, QString* problem) override
  {
    if (!createProfileProblem.isEmpty()) {
      *problem = createProfileProblem;
      return false;
    }
    createdProfiles.push_back(name);
    QDir().mkpath(store().profiles + "/" + name);
    return true;
  }
  bool profileLocalSettings() const override { return localSettings; }
  void enableProfileLocalSettings() override
  {
    ++localSettingsEnabled;
    localSettings = true;
  }
  QString profilePath() const override { return profileDir; }
  QString profileIniPath(const QString& iniName) const override
  {
    const auto it = iniPaths.find(iniName);
    return it != iniPaths.end() ? it->second : profileDir + "/" + iniName;
  }

  // ---- plugins

  FPlugin* plugin(const QString& name)
  {
    for (auto& p : plugins) {
      if (p.name.compare(name, Qt::CaseInsensitive) == 0) {
        return &p;
      }
    }
    return nullptr;
  }
  bool pluginMissing(const QString& name) const override
  {
    const auto* p = const_cast<FakeHost*>(this)->plugin(name);
    return p == nullptr || p->missing;
  }
  void setPluginEnabled(const QString& name, bool enabled) override
  {
    if (auto* p = plugin(name)) {
      p->enabled = enabled;
    }
  }
  QStringList pluginNames() const override
  {
    QStringList names;
    for (const auto& p : plugins) {
      names.append(p.name);
    }
    return names;
  }
  int pluginPriority(const QString& name) const override
  {
    const auto* p = const_cast<FakeHost*>(this)->plugin(name);
    return p ? p->priority : -1;
  }
  bool pluginIsMaster(const QString& name) const override
  {
    const auto* p = const_cast<FakeHost*>(this)->plugin(name);
    return p && p->master;
  }
  void setPluginOrder(const QStringList& order) override { pluginOrder = order; }
  void savePluginList() override
  {
    ++pluginSaves;
    if (throwSave) {
      throw std::runtime_error("save broke");
    }
  }

  // ---- categories

  int categoryOfNexus(int nexusId) const override
  {
    for (const auto& c : categories) {
      if (c.nexusId == nexusId) {
        return c.id;
      }
    }
    return 0;
  }
  int categoryByName(const QString& name) const override
  {
    for (const auto& c : categories) {
      if (c.name.compare(name, Qt::CaseInsensitive) == 0) {
        return c.id;
      }
    }
    return 0;
  }
  int addCategory(const QString& name, const QString&, int nexusId) override
  {
    if (name == "refused") {
      return 0;
    }
    categories.push_back({nextCategory, name, nexusId});
    return nextCategory++;
  }
  QString categoryName(int id) const override
  {
    for (const auto& c : categories) {
      if (c.id == id) {
        return c.name;
      }
    }
    return {};
  }

  // ---- instances

  bool canChangeInstance() const override { return canChange; }
  QString instancePath(const QString& name) const override
  {
    return store().base + "/instances/" + name;
  }
  QStringList globalInstancePaths() const override { return globalInstances; }
  QString globalInstancesRootPath() const override { return instancesRoot; }
  InstanceResult createInstance(const QString& name, NewInstance& created,
                                QStringList& log) override
  {
    newInstanceName = name;
    log             = instanceLog;
    if (instanceResult == InstanceResult::Created) {
      created = newInstance;
      QDir().mkpath(created.dataPath);
      if (onCreateInstance) {
        onCreateInstance(created.dataPath);
      }
    }
    return instanceResult;
  }
  QDir instanceDir() const override { return settledDir; }
  bool themeChoiceCompleted() const override { return themeDone; }
  std::optional<QString> styleName() const override { return style; }
  bool restartInto(const NewInstance&) override
  {
    ++restartCalls;
    return restarts;
  }

  // ---- the user

  void warn(const QString& title, const QString& text) override
  {
    warned.push_back(title + "|" + text);
  }
  void inform(const QString& title, const QString& text) override
  {
    informed.push_back(title + "|" + text);
  }
  bool confirm(const QString& title, const QString& text) override
  {
    confirmed.push_back(title + "|" + text);
    if (confirms.empty()) {
      return false;
    }
    const bool a = confirms.front();
    confirms.pop_front();
    return a;
  }
  Answer askYesNoCancel(const QString& title, const QString& text) override
  {
    asked.push_back(title + "|" + text);
    if (yesNoCancels.empty()) {
      return Answer::Cancel;
    }
    const auto a = yesNoCancels.front();
    yesNoCancels.pop_front();
    return a;
  }
  bool confirmRestart(const QString& title, const QString& text) override
  {
    notices.push_back(title + "|" + text);
    if (restartAnswers.empty()) {
      return true;
    }
    const bool a = restartAnswers.front();
    restartAnswers.pop_front();
    return a;
  }
  ExistingChoice askExisting(const QStringList& names, int) override
  {
    existingAsked.push_back(names);
    if (existing.empty()) {
      return ExistingChoice::Cancel;
    }
    const auto a = existing.front();
    existing.pop_front();
    return a;
  }
  DeletedChoice askDeleted(const QStringList& names, int) override
  {
    deletedAsked.push_back(names);
    if (deleted.empty()) {
      return DeletedChoice::Cancel;
    }
    const auto a = deleted.front();
    deleted.pop_front();
    return a;
  }
  bool confirmLowSpace(const QStringList& lines) override
  {
    lowSpaceShown.push_back(lines);
    if (lowSpace.empty()) {
      return false;
    }
    const bool a = lowSpace.front();
    lowSpace.pop_front();
    return a;
  }
  bool confirmIssues(const QStringList& issues) override
  {
    issuesShown.push_back(issues);
    if (issuesAnswers.empty()) {
      return false;
    }
    const bool a = issuesAnswers.front();
    issuesAnswers.pop_front();
    return a;
  }
  void status(const QString& text) override { notices.push_back("status|" + text); }
  void beep() override { ++beeps; }
  void openUrl(const QUrl& url) override { urls.push_back(url.toString()); }
};
}  // namespace coltest

// the program's store is the test's
ICollectionStore& defaultCollectionStore()
{
  return coltest::store();
}

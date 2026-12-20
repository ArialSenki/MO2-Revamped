// MO2 Revamped: tests for what a plugin gets of the organizer (not shipped):
// organizerproxy.cpp and its child proxies (downloadmanagerproxy.cpp, modlistproxy.cpp,
// pluginlistproxy.cpp, gamefeaturesproxy.cpp) over a stand-in core (organizerproxy_fakes.h),
// with every call checked, the callbacks of a plugin that is on, off or disconnected; and
// the real game_features.cpp and previewgenerator.cpp with fake game and preview plugins.
// Nothing is read or written on disk; no window is shown (the preview widgets are only
// made), so no desktop is needed.
// Build and run: coverage.ps1 -Only organizer -OnlyTests organizerproxy_test
#include "downloadmanagerproxy.h"
#include "game_features.h"
#include "gamefeaturesproxy.h"
#include "modlistproxy.h"
#include "organizerpluginhost.h"
#include "organizerproxy.h"
#include "pluginhost.h"
#include "pluginlistproxy.h"
#include "previewgenerator.h"

#include "testkit.h"
#include "testlog.h"

#include <moddatachecker.h>
#include <moddatacontent.h>

#include <ifiletree.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QScreen>

using namespace MOBase;
using proxy_test::take;
using proxy_test::token;

// shared/util.cpp installs the crash handlers on the threads it starts
void setExceptionHandlers() {}

PluginContainer::PluginContainer(std::unique_ptr<OrganizerPluginHost> h)
    : host(h.release())
{}

namespace
{

// ---------------------------------------------------------------- fake plugins

class Plugin : public IPlugin
{
public:
  QString m_name = "TestPlugin";

  bool init(IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
};

class Game : public IPluginGame
{
public:
  explicit Game(QString name) : m_name(std::move(name)) {}
  QString m_name;

  QString gameName() const override { return m_name; }
  QString gameShortName() const override { return m_name; }
  QString gameNexusName() const override { return {}; }
  QStringList primarySources() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  QMap<QString, QDir> secondaryDataDirectories() const override { return {}; }
  QStringList DLCPlugins() const override { return {}; }
  QStringList CCPlugins() const override { return {}; }
  QString displayGameName() const override { return m_name; }
  QStringList validShortNames() const override { return {}; }
  bool init(IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return true; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return {}; }
  int nexusGameID() const override { return 0; }
  bool looksValid(QDir const&) const override { return true; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

class Preview : public IPluginPreview
{
public:
  QString m_name;
  std::set<QString> extensions;
  bool archives = false;

  Preview(QString name, std::set<QString> exts, bool a)
      : m_name(std::move(name)), extensions(std::move(exts)), archives(a)
  {}

  bool init(IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
  std::set<QString> supportedExtensions() const override { return extensions; }
  bool supportsArchives() const override { return archives; }
  QWidget* genFilePreview(const QString& file, const QSize& size) const override
  {
    return label(m_name + " file " + file, size);
  }
  QWidget* genDataPreview(const QByteArray& data, const QString& file,
                          const QSize& size) const override
  {
    return label(m_name + " data " + file + " " + QString::fromUtf8(data), size);
  }
  static QWidget* label(const QString& text, const QSize& size)
  {
    auto* w = new QLabel(text);
    w->setMaximumSize(size);
    return w;
  }
};

// a feature that isn't combined with the others: the first one wins
class Marker : public details::GameFeatureCRTP<Marker>
{
public:
  explicit Marker(QString n) : name(std::move(n)) {}
  QString name;
};

class Other : public details::GameFeatureCRTP<Other>
{};

class Checker : public ModDataChecker
{
public:
  CheckReturn answer = CheckReturn::INVALID;
  mutable int fixed  = 0;

  explicit Checker(CheckReturn a) : answer(a) {}
  CheckReturn dataLooksValid(std::shared_ptr<const IFileTree>) const override
  {
    return answer;
  }
  std::shared_ptr<IFileTree> fix(std::shared_ptr<IFileTree> tree) const override
  {
    ++fixed;
    return tree;
  }
};

class Contents : public ModDataContent
{
public:
  std::vector<Content> all;
  std::vector<int> found;

  std::vector<Content> getAllContents() const override { return all; }
  std::vector<int> getContentsFor(std::shared_ptr<const IFileTree>) const override
  {
    return found;
  }
};

class Host : public IPluginHost
{
public:
  std::function<void()> gameChanged;

  IOrganizer* createOrganizer(PluginContainer*, IPlugin*) override { return nullptr; }
  void startPlugin(IOrganizer*, QMainWindow*) override {}
  void stopPlugin(IOrganizer*) override {}
  void registerPluginSettings(IPlugin*) override {}
  void unregisterPluginSettings(IPlugin*) override {}
  void clearPluginSettings() override {}
  void blacklistPlugin(const QString&) override {}
  bool isBlacklisted(const QString&) const override { return false; }
  void giveInstallationManager(IPluginInstaller*) override {}
  const IPluginGame* managedGame() const override { return nullptr; }
  QVariant persistent(const QString&, const QString&, const QVariant& def) const override
  {
    return def;
  }
  void setPersistent(const QString&, const QString&, const QVariant&) override {}
  IPluginDiagnose* diagnose() override { return nullptr; }
  void connectPlugins(PluginContainer*) override {}
  void onManagedGameChanged(QObject*, std::function<void()> f) override
  {
    gameChanged = std::move(f);
  }
};

// everything a proxy is made on
struct World
{
  OrganizerCore core;
  PluginContainer container;
  Host host;
  GameFeatures features{&container, &host};
  Plugin plugin;

  World() { container.features = &features; }

  // what PluginContainer (through OrganizerPluginHost) does to start and stop a plugin
  std::unique_ptr<OrganizerProxy> proxy()
  {
    return std::make_unique<OrganizerProxy>(&core, &container, &plugin);
  }
};

void wait(int ms)
{
  QElapsedTimer t;
  t.start();
  while (t.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  }
}
}  // namespace

// the container starts and stops the plugins' organizers: it is a friend of OrganizerProxy
void PluginContainer::start(OrganizerProxy* proxy)
{
  proxy->connectSignals();
}

void PluginContainer::stop(OrganizerProxy* proxy)
{
  proxy->disconnectSignals();
}

namespace
{
void testForwarding()
{
  World w;
  auto p         = w.proxy();
  IOrganizer& o  = *p;
  take();

  CHECK(p->plugin() == &w.plugin);
  CHECK(o.profileName() == "profile name");
  CHECK(o.profilePath() == "profile path");
  CHECK(o.downloadsPath() == "downloads path");
  CHECK(o.overwritePath() == "overwrite path");
  CHECK(o.basePath() == "base path");
  CHECK(o.modsPath() == "mods path");
  CHECK(o.appVersion() == VersionInfo(2, 5, 4));
  CHECK(o.getGame("Skyrim") == token<IPluginGame>(3));
  GuessedValue<QString> name("new mod", GUESS_USER);
  CHECK(o.createMod(name) == token<IModInterface>(4));
  o.modDataChanged(token<IModInterface>(9));
  CHECK(o.pluginSetting("p", "k") == QVariant("p/k"));
  o.setPluginSetting("p", "k", 5);
  CHECK(o.persistent("p", "k", "d") == QVariant("p.k.d"));
  o.setPersistent("p", "k", "v", false);
  CHECK(o.pluginDataPath() == "plugin data path");
  o.refresh(true);
  CHECK(o.installMod("a.zip", "A") == token<IModInterface>(5));
  CHECK(o.resolvePath("f") == "resolved f");
  CHECK(o.listDirectories("d") == QStringList{"d/sub"});
  CHECK(o.getFileOrigins("f") == QStringList{"origin f"});
  CHECK(o.profile() == token<IProfile>(6));
  CHECK(o.managedGame() == token<IPluginGame>(7));
  CHECK(take() == QStringList{"core.game Skyrim", "core.createMod new mod",
                              "core.modDataChanged 144", "core.setSetting p k 5",
                              "core.setPersistent p k v 0", "core.refresh 1",
                              "core.install a.zip -1 0 0 A"});

  // the files, by a filter or by glob patterns (any of them)
  w.core.files = {"one.esp", "two.esm", "abc.txt", "bcd.ini"};
  CHECK(o.findFiles("data",
                    [](const QString& f) {
                      return f.endsWith(".txt");
                    }) == QStringList{"abc.txt"});
  CHECK(o.findFiles("data", QStringList{"*.esp", "b*"}) ==
        QStringList{"one.esp", "bcd.ini"});
  CHECK(o.findFiles("data", QStringList{}).isEmpty());

  // the patterns: ?, sets of characters, several *, whatever the case
  w.core.files = {"", "xac", "XBC", "xc", "xzc", "a.esp", "b.ESM", "c.esq", "a1b2c",
                  "ab", "abc", "a]"};
  const auto matching = [&](const QString& pattern) {
    return o.findFiles("data", QStringList{pattern});
  };
  CHECK(matching("") == QStringList{""});
  CHECK(matching("a?c") == QStringList{"abc"});
  CHECK(matching("*.es[pml]") == QStringList{"a.esp", "b.ESM"});
  CHECK(matching("[ab].es?") == QStringList{"a.esp", "b.ESM"});
  CHECK(matching("[bz].esp").isEmpty());
  CHECK(matching("a*b*c") == QStringList{"a1b2c", "abc"});
  CHECK(matching("abc**") == QStringList{"abc"});
  CHECK(matching("x*[AB]c") == QStringList{"xac", "XBC"});
  // a set that matches nothing after * isn't passed over
  CHECK(matching("x[ab]c") == QStringList{"xac", "XBC"});
  CHECK(matching("*[ab]c") == QStringList{"xac", "XBC", "abc"});
  // a set left open matches nothing
  CHECK(matching("[ab").isEmpty());
  CHECK(matching("a[b").isEmpty());
  CHECK(matching("*[c").isEmpty());
  // a ] with no [ before it matches nothing by itself, and is passed over after *
  CHECK(matching("a]").isEmpty());
  CHECK(matching("*].esp") == QStringList{"a.esp"});
  w.core.files = {"one.esp", "two.esm", "abc.txt", "bcd.ini"};
  const auto infos = o.findFileInfos("data", [](const IOrganizer::FileInfo& i) {
    return i.filePath.endsWith(".esm");
  });
  CHECK(infos.size() == 1 && infos[0].filePath == "data/two.esm");

  // (aliased: a shared_ptr that owned it would write into it)
  const auto tree = std::shared_ptr<const IFileTree>(std::shared_ptr<void>(),
                                                     token<const IFileTree>(11));
  w.core.m_VirtualFileTree.tree = tree;
  CHECK(o.virtualFileTree() == tree);

  // a plugin is asked by name or by itself
  CHECK(o.isPluginEnabled("TestPlugin"));
  CHECK(o.isPluginEnabled(&w.plugin));
  w.container.disabledNames << "TestPlugin";
  w.container.disabled.insert(&w.plugin);
  CHECK(!o.isPluginEnabled("TestPlugin"));
  CHECK(!o.isPluginEnabled(&w.plugin));

  // the bridge for Nexus requests carries the plugin's name
  auto* bridge = static_cast<NexusBridge*>(o.createNexusBridge());
  CHECK(bridge->container == &w.container);
  CHECK(bridge->subModule == "TestPlugin");
  delete bridge;
}

void testRunning()
{
  World w;
  auto p        = w.proxy();
  IOrganizer& o = *p;
  take();

  ProcessRunner::launched = reinterpret_cast<HANDLE>(0x1234);
  CHECK(o.startApplication("tool.exe", {"-a", "b"}, "cwd", "profile", "overwrite", true) ==
        reinterpret_cast<HANDLE>(0x1234));
  CHECK(take() == QStringList{"runner.set tool.exe [-a|b] cwd profile overwrite 1",
                              "runner.run"});
  CHECK(kit::logHas("a plugin has requested to start an application"));

  // waiting: with a refresh, the runner waits for it too
  using R = ProcessRunner;
  R::result   = R::Completed;
  R::code     = 3;
  DWORD code  = 0;
  const HANDLE self = ::GetCurrentProcess();
  CHECK(o.waitForApplication(self, true, &code));
  CHECK(code == 3);
  const int all = R::ForceWait | R::TriggerRefresh | R::WaitForRefresh;
  CHECK(take() == QStringList{QString("runner.wait %1 %2")
                                  .arg(all)
                                  .arg(static_cast<int>(UILocker::OutputRequired)),
                              QString("runner.attach %1")
                                  .arg(reinterpret_cast<quintptr>(self))});
  CHECK(kit::logHas(" to complete, pid " + std::to_string(::GetCurrentProcessId())));

  CHECK(o.waitForApplication(self, false, nullptr));
  CHECK(take().first() == QString("runner.wait %1 %2")
                              .arg(static_cast<int>(R::ForceWait))
                              .arg(static_cast<int>(UILocker::OutputRequired)));

  // anything but a completed run is a failure
  for (const auto r : {R::Cancelled, R::ForceUnlocked, R::Error, R::Running}) {
    R::result = r;
    R::code   = static_cast<DWORD>(r) + 10;
    CHECK(!o.waitForApplication(self, true, &code));
    CHECK(code == static_cast<DWORD>(r) + 10);
  }
  R::result = R::Completed;
  kit::logLines().clear();
  CHECK(o.waitForApplication(nullptr, true, nullptr));
  CHECK(kit::logHas("unknown (probably already completed)"));
}

void testCallbacks()
{
  const auto start = &PluginContainer::start;
  const auto stop  = &PluginContainer::stop;

  World w;
  auto p        = w.proxy();
  IOrganizer& o = *p;

  QStringList got;
  bool answer = true;
  take();
  CHECK(o.onAboutToRun([&](const QString& binary) {
    got << "run " + binary;
    return answer;
  }));
  CHECK(o.onAboutToRun([&](const QString& binary, const QDir& cwd, const QString& args) {
    got << "run3 " + binary + " " + cwd.path() + " " + args;
    return true;
  }));
  CHECK(o.onFinishedRun([&](const QString& binary, unsigned int code) {
    got << QString("finished %1 %2").arg(binary).arg(code);
  }));
  CHECK(o.onNextRefresh(
      [&] {
        got << "refreshed";
      },
      true));
  CHECK(o.onNextRefresh(
      [&] {
        got << "refreshed later";
      },
      false));
  CHECK(take() == QStringList{"core.onNextRefresh 2 0", "core.onNextRefresh 2 1"});

  QMainWindow* window = token<QMainWindow>(20);
  CHECK(o.onUserInterfaceInitialized([&](QMainWindow* m) {
    got << QString("ui %1").arg(m == window);
  }));
  CHECK(o.onProfileCreated([&](IProfile*) {
    got << "created";
  }));
  CHECK(o.onProfileRenamed([&](IProfile*, const QString& a, const QString& b) {
    got << "renamed " + a + " " + b;
  }));
  CHECK(o.onProfileRemoved([&](const QString& n) {
    got << "removed " + n;
  }));
  CHECK(o.onProfileChanged([&](IProfile* a, IProfile* b) {
    got << QString("changed %1 %2").arg(a != nullptr).arg(b != nullptr);
  }));
  CHECK(o.onPluginSettingChanged([&](const QString& plugin, const QString& key,
                                     const QVariant& a, const QVariant& b) {
    got << "setting " + plugin + " " + key + " " + a.toString() + " " + b.toString();
  }));
  Plugin other;
  other.m_name = "Other";
  CHECK(o.onPluginEnabled([&](const IPlugin* x) {
    got << "enabled " + x->name();
  }));
  CHECK(o.onPluginEnabled("OTHER", [&] {
    got << "other is on";
  }));
  CHECK(o.onPluginDisabled([&](const IPlugin* x) {
    got << "disabled " + x->name();
  }));
  CHECK(o.onPluginDisabled("other", [&] {
    got << "other is off";
  }));

  // the child proxies' callbacks
  auto* downloads = o.downloadManager();
  CHECK(downloads->onDownloadComplete([&](int i) {
    got << QString("complete %1").arg(i);
  }));
  CHECK(downloads->onDownloadPaused([&](int i) {
    got << QString("paused %1").arg(i);
  }));
  CHECK(downloads->onDownloadFailed([&](int i) {
    got << QString("failed %1").arg(i);
  }));
  CHECK(downloads->onDownloadRemoved([&](int i) {
    got << QString("removed dl %1").arg(i);
  }));
  auto* mods = o.modList();
  CHECK(mods->onModInstalled([&](IModInterface*) {
    got << "installed";
  }));
  CHECK(mods->onModRemoved([&](const QString& n) {
    got << "mod removed " + n;
  }));
  CHECK(mods->onModStateChanged([&](const std::map<QString, IModList::ModStates>& m) {
    got << QString("states %1").arg(m.size());
  }));
  CHECK(mods->onModMoved([&](const QString& n, int a, int b) {
    got << QString("mod moved %1 %2 %3").arg(n).arg(a).arg(b);
  }));
  auto* plugins = o.pluginList();
  CHECK(plugins->onRefreshed([&] {
    got << "plugins refreshed";
  }));
  CHECK(plugins->onPluginMoved([&](const QString& n, int a, int b) {
    got << QString("plugin moved %1 %2 %3").arg(n).arg(a).arg(b);
  }));
  CHECK(plugins->onPluginStateChanged(
      [&](const std::map<QString, IPluginList::PluginStates>& m) {
        got << QString("plugin states %1").arg(m.size());
      }));

  // emits every signal of the program and says whether a launch went ahead
  const auto emitAll = [&] {
    got.clear();
    const bool launch = w.core.aboutToRun("game.exe", QDir("d"), "-x");
    w.core.finishedRun("game.exe", 2);
    w.core.refreshed();
    w.core.uiInitialized(window);
    w.core.profileCreatedSignal(token<IProfile>(1));
    w.core.profileRenamed(token<IProfile>(1), "a", "b");
    w.core.profileRemoved("gone");
    w.core.profileChanged(nullptr, token<IProfile>(1));
    w.core.settingChanged("P", "k", 1, 2);
    w.core.enabled(&other);
    w.core.disabled(&other);
    w.core.enabled(&w.plugin);
    w.core.disabled(&w.plugin);
    w.core.downloads.complete(1);
    w.core.downloads.paused(2);
    w.core.downloads.failed(3);
    w.core.downloads.removed(4);
    w.core.mods.installed(nullptr);
    w.core.mods.removed("m");
    w.core.mods.stateChanged({{"m", IModList::STATE_ACTIVE}});
    w.core.mods.moved("m", 1, 2);
    w.core.pluginsList.refreshed();
    w.core.pluginsList.moved("p", 3, 4);
    w.core.pluginsList.stateChanged({{"p", IPluginList::STATE_ACTIVE}});
    return launch;
  };

  const QStringList runs = {"run game.exe", "run3 game.exe d -x", "finished game.exe 2",
                            "refreshed", "refreshed later"};

  // before it is started only what was registered with the program itself runs
  CHECK(emitAll());
  CHECK(got == runs);

  start(p.get());
  CHECK(emitAll());
  const QStringList always = {"ui 1"};
  const QStringList profiles = {"created", "renamed a b", "removed gone", "changed 0 1",
                                "setting P k 1 2", "enabled Other", "other is on",
                                "disabled Other", "other is off", "enabled TestPlugin",
                                "disabled TestPlugin"};
  const QStringList children = {"complete 1",       "paused 2",
                                "failed 3",         "removed dl 4",
                                "installed",        "mod removed m",
                                "states 1",         "mod moved m 1 2",
                                "plugins refreshed", "plugin moved p 3 4",
                                "plugin states 1"};
  CHECK(got == runs + always + profiles + children);

  // a launch the plugin refuses is stopped
  answer = false;
  CHECK(!emitAll());
  answer = true;

  // turned off, the plugin hears only about the interface and the plugins; it
  // doesn't stop launches
  w.container.disabled.insert(&w.plugin);
  answer = false;
  CHECK(emitAll());
  CHECK(got == always + QStringList{"setting P k 1 2", "enabled Other", "other is on",
                                    "disabled Other", "other is off",
                                    "enabled TestPlugin", "disabled TestPlugin"});
  w.container.disabled.clear();
  answer = true;

  // stopped (the plugin is being unloaded), nothing reaches it any more, not even the
  // callbacks it registered with the program itself
  stop(p.get());
  answer = false;
  CHECK(emitAll());
  CHECK(got.isEmpty());
  CHECK(w.core.aboutToRun.num_slots() == 0);
  CHECK(w.core.finishedRun.num_slots() == 0);
  CHECK(w.core.refreshed.num_slots() == 0);

  // callbacks that have run are forgotten when the next one is registered
  for (int i = 0; i < 3; ++i) {
    CHECK(o.onNextRefresh([] {}, false));
    w.core.refreshed.disconnect_all_slots();
  }

  // gone, the proxy has disconnected from every signal it connected to
  CHECK(o.onAboutToRun([](const QString&) {
    return false;
  }));
  CHECK(o.onFinishedRun([](const QString&, unsigned int) {}));
  CHECK(o.onNextRefresh([] {}, false));
  start(p.get());
  p.reset();
  CHECK(w.core.aboutToRun.num_slots() == 0);
  CHECK(w.core.finishedRun.num_slots() == 0);
  CHECK(w.core.refreshed.num_slots() == 0);
  CHECK(w.core.aboutToRun("game.exe", QDir("d"), ""));
  CHECK(w.core.profileCreatedSignal.num_slots() == 0);
  CHECK(w.core.settingChanged.num_slots() == 0);
  CHECK(w.core.downloads.complete.num_slots() == 0);
  CHECK(w.core.mods.installed.num_slots() == 0);
  CHECK(w.core.pluginsList.refreshed.num_slots() == 0);
}

// an installer that keeps the manager it is given
class Installer : public IPluginInstaller
{
public:
  bool init(IOrganizer*) override { return true; }
  QString name() const override { return "Installer"; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
  unsigned int priority() const override { return 0; }
  bool isManualInstaller() const override { return false; }
  bool isArchiveSupported(std::shared_ptr<const IFileTree>) const override
  {
    return false;
  }
  IInstallationManager* given() const { return manager(); }
};

// organizerpluginhost.cpp: what the plugin container asks of the running program
void testPluginHost()
{
  OrganizerCore core;
  PluginContainer none(static_cast<OrganizerCore*>(nullptr));
  CHECK(none.host == nullptr);
  PluginContainer container(&core);
  CHECK(container.host != nullptr);
  std::unique_ptr<IPluginHost> host(container.host);
  GameFeatures features(&container, nullptr);
  container.features = &features;
  Plugin plugin;
  take();

  // the organizer of a plugin, started and stopped
  std::unique_ptr<IOrganizer> organizer(host->createOrganizer(&container, &plugin));
  CHECK(organizer != nullptr && organizer->profileName() == "profile name");
  QStringList got;
  organizer->onProfileChanged([&](IProfile* a, IProfile* b) {
    got << QString("changed %1 %2")
               .arg(a != nullptr)
               .arg(reinterpret_cast<quintptr>(b));
  });
  organizer->onUserInterfaceInitialized([&](QMainWindow* w) {
    got << QString("ui %1").arg(reinterpret_cast<quintptr>(w));
  });
  host->startPlugin(organizer.get(), nullptr);
  CHECK(got == QStringList{"changed 0 96"});  // the current profile
  CHECK(core.profileRemoved.num_slots() == 1);
  host->stopPlugin(organizer.get());
  CHECK(core.profileRemoved.num_slots() == 0);
  got.clear();
  host->startPlugin(organizer.get(), token<QMainWindow>(20));
  CHECK(got == QStringList{"changed 0 96", "ui 320"});

  // the settings, persistent values, the installation manager and the program
  host->registerPluginSettings(&plugin);
  host->unregisterPluginSettings(&plugin);
  host->clearPluginSettings();
  host->blacklistPlugin("bad.dll");
  CHECK(host->isBlacklisted("bad.dll") && !host->isBlacklisted("good.dll"));
  Installer installer;
  host->giveInstallationManager(&installer);
  CHECK(installer.given() == token<IInstallationManager>(8));
  CHECK(host->managedGame() == token<IPluginGame>(7));
  CHECK(host->persistent("p", "k", "d") == QVariant("p.k.d"));
  host->setPersistent("p", "k", "v");
  CHECK(host->diagnose() == static_cast<IPluginDiagnose*>(&core));
  host->connectPlugins(&container);
  CHECK(core.connected == &container);
  CHECK(take() == QStringList{"settings.register TestPlugin",
                              "settings.unregister TestPlugin", "settings.clear",
                              "settings.blacklist bad.dll",
                              "core.setPersistent p k v 1"});

  auto context = std::make_unique<QObject>();
  int changes  = 0;
  host->onManagedGameChanged(context.get(), [&] {
    ++changes;
  });
  emit core.managedGameChanged(nullptr);
  CHECK(changes == 1);
  context.reset();
  emit core.managedGameChanged(nullptr);
  CHECK(changes == 1);
}

void testChildProxies()
{
  World w;
  auto p        = w.proxy();
  IOrganizer& o = *p;
  take();

  auto* d = o.downloadManager();
  CHECK(d->startDownloadURLs({"u1", "u2"}) == 41);
  CHECK(d->startDownloadNexusFile(1, 2) == 42);
  CHECK(d->downloadPath(3) == "path of 3");
  CHECK(take() == QStringList{"dm.urls u1 u2", "dm.nexus 1 2"});

  auto* m = o.modList();
  CHECK(m->displayName("x") == "display x");
  CHECK(m->allMods() == QStringList{"a", "b"});
  CHECK(m->allModsByProfilePriority(token<IProfile>(2)) == QStringList{"32"});
  CHECK(m->getMod("g") == token<IModInterface>(1));
  CHECK(m->removeMod(token<IModInterface>(1)));
  CHECK(m->renameMod(token<IModInterface>(1), "n") == token<IModInterface>(2));
  CHECK(m->state("s") == IModList::STATE_ACTIVE);
  CHECK(m->setActive("a", true));
  CHECK(m->setActive(QStringList{"a", "b"}, false) == 2);
  CHECK(m->priority("q") == 7);
  CHECK(m->setPriority("q", 2));
  CHECK(take() == QStringList{"ml.get g", "ml.remove 16", "ml.rename 16 n", "ml.state s",
                              "ml.active a 1", "ml.actives a,b 0", "ml.priority q",
                              "ml.setPriority q 2"});

  auto* l = o.pluginList();
  CHECK(l->pluginNames() == QStringList{"x.esp", "y.esm"});
  CHECK(l->state("s") == IPluginList::STATE_INACTIVE);
  l->setState("s", IPluginList::STATE_ACTIVE);
  CHECK(l->priority("q") == 3);
  CHECK(l->setPriority("q", 1));
  CHECK(l->loadOrder("q") == 5);
  l->setLoadOrder({"a", "b"});
  CHECK(l->masters("q") == QStringList{"master of q"});
  CHECK(l->origin("q") == "origin of q");
#pragma warning(suppress : 4996)  // the deprecated name plugins still call
  CHECK(l->isMaster("master"));
  CHECK(l->hasMasterExtension("mext") && !l->hasMasterExtension("x"));
  CHECK(l->hasLightExtension("lext") && !l->hasLightExtension("x"));
  CHECK(l->isMasterFlagged("master") && !l->isMasterFlagged("x"));
  CHECK(l->isMediumFlagged("medium") && !l->isMediumFlagged("x"));
  CHECK(l->isLightFlagged("light") && !l->isLightFlagged("x"));
  CHECK(l->hasNoRecords("empty") && !l->hasNoRecords("x"));
  const QStringList calls = take();
  CHECK(calls.size() == 19);
  CHECK(calls.contains("pl.setState s 2"));
  CHECK(calls.contains("pl.setLoadOrder a,b"));
}

// the features a plugin registers through its organizer
void testFeatureProxy()
{
  World w;
  Game skyrim("Skyrim"), oblivion("Oblivion");
  w.container.game = &skyrim;
  auto p           = w.proxy();
  IGameFeatures* g = static_cast<IOrganizer*>(p.get())->gameFeatures();

  auto one   = std::make_shared<Marker>("one");
  auto two   = std::make_shared<Marker>("two");
  auto three = std::make_shared<Marker>("three");

  CHECK(g->gameFeature<Marker>() == nullptr);
  CHECK(g->registerFeature(QStringList{"Oblivion"}, one, 0, false));
  CHECK(g->gameFeature<Marker>() == nullptr);  // another game's
  CHECK(g->registerFeature(&skyrim, two, 0, false));
  CHECK(g->gameFeature<Marker>() == two);
  CHECK(!g->registerFeature(&skyrim, two, 0, false));  // already there
  CHECK(kit::logHas("cannot register feature multiple time"));
  // replacing drops this plugin's earlier features of the kind
  CHECK(g->registerFeature(three, 5, true));
  CHECK(g->gameFeature<Marker>() == three);
  CHECK(w.features.gameFeature<Marker>() == three);
  CHECK(!w.features.gameHasFeature<Other>(&skyrim));
  CHECK(g->unregisterFeature(three));
  CHECK(!g->unregisterFeature(three));
  CHECK(g->gameFeature<Marker>() == nullptr);

  CHECK(g->registerFeature(one, 0, false));
  CHECK(g->registerFeature(two, 1, false));
  CHECK(g->unregisterFeatures<Marker>() == 2);
  CHECK(g->unregisterFeatures<Marker>() == 0);
  CHECK(g->unregisterFeatures<Other>() == 0);
}

void testGameFeatures()
{
  World w;
  Game skyrim("Skyrim"), oblivion("Oblivion");
  Plugin tool, second;

  QList<const ModDataContent*> updates;
  QObject::connect(&w.features, &GameFeatures::modDataContentUpdated,
                   [&](const ModDataContent* c) {
                     updates << c;
                   });

  CHECK(!w.features.featuresKnown());
  CHECK(!w.features.gameHasFeature<Marker>(&skyrim));

  auto own = std::make_shared<Marker>("game's");
  auto all = std::make_shared<Marker>("tool's");
  auto old = std::make_shared<Marker>("oblivion's");
  // with no managed game yet nothing is current
  CHECK(w.features.registerGameFeature(&skyrim, {"Skyrim"}, own, 0));
  CHECK(w.features.featuresKnown());
  CHECK(w.features.gameFeature<Marker>() == nullptr);
  CHECK(w.features.gameHasFeature<Marker>(&skyrim));
  CHECK(!w.features.gameHasFeature<Marker>(&oblivion));
  CHECK(!w.features.gameHasFeature<Marker>(nullptr));

  // the managed game appears: the host says so
  w.container.game = &skyrim;
  CHECK(w.host.gameChanged != nullptr);
  w.host.gameChanged();
  CHECK(w.features.gameFeature<Marker>() == own);

  // a plugin that isn't the game comes before the game's own
  CHECK(w.features.registerGameFeature(&tool, {}, all, 10));
  CHECK(w.features.gameFeature<Marker>() == all);
  CHECK(w.features.gameHasFeature<Marker>(&oblivion));  // for every game
  CHECK(w.features.registerGameFeature(&oblivion, {"Oblivion"}, old, 0));
  CHECK(w.features.gameFeature<Marker>() == all);

  // a disabled plugin's features go, a moment after the container says so
  w.container.disabled.insert(&tool);
  emit w.container.pluginDisabled(&tool);
  CHECK(w.features.gameFeature<Marker>() == all);
  wait(300);
  CHECK(w.features.gameFeature<Marker>() == own);
  w.container.disabled.clear();
  emit w.container.pluginEnabled(&tool);
  wait(300);
  CHECK(w.features.gameFeature<Marker>() == all);

  // an unregistered plugin's features are dropped at once from the list, and from the
  // current ones a moment later
  emit w.container.pluginUnregistered(&tool);
  wait(300);
  CHECK(w.features.gameFeature<Marker>() == own);
  CHECK(!w.features.gameHasFeature<Marker>(nullptr));
  emit w.container.pluginRegistered(&tool);
  wait(300);
  CHECK(w.features.gameFeature<Marker>() == own);

  w.container.game = &oblivion;
  w.host.gameChanged();
  CHECK(w.features.gameFeature<Marker>() == old);
  w.container.game = &skyrim;
  w.host.gameChanged();

  // the checkers of a mod's layout, combined
  using R = ModDataChecker::CheckReturn;
  CHECK(w.features.gameFeature<ModDataChecker>() == nullptr);
  auto invalid = std::make_shared<Checker>(R::INVALID);
  auto fixes   = std::make_shared<Checker>(R::FIXABLE);
  auto fixes2  = std::make_shared<Checker>(R::FIXABLE);
  w.features.registerGameFeature(&skyrim, {}, invalid, 0);
  auto combined = w.features.gameFeature<ModDataChecker>();
  CHECK(combined != nullptr);
  const std::shared_ptr<IFileTree> tree(std::shared_ptr<void>(), token<IFileTree>(30));
  CHECK(combined->dataLooksValid(tree) == R::INVALID);
  CHECK(combined->fix(tree) == nullptr);
  w.features.registerGameFeature(&skyrim, {}, fixes, 0);
  w.features.registerGameFeature(&skyrim, {}, fixes2, 0);
  CHECK(combined->dataLooksValid(tree) == R::FIXABLE);
  CHECK(combined->fix(tree) == tree);
  CHECK(fixes->fixed == 1 && fixes2->fixed == 0);  // the first that can
  fixes2->answer = R::VALID;
  CHECK(combined->dataLooksValid(tree) == R::VALID);
  CHECK(combined->fix(tree) == nullptr);

  // the contents, with every plugin's ids made into one list
  CHECK(w.features.gameFeature<ModDataContent>() == nullptr);
  auto first  = std::make_shared<Contents>();
  first->all  = {{10, "a", "ia"}, {20, "b", "ib", true}};
  first->found = {20, 99, 10};
  auto next   = std::make_shared<Contents>();
  next->all   = {{10, "c", "ic"}};
  next->found = {10};
  updates.clear();
  w.features.registerGameFeature(&skyrim, {}, first, 0);
  w.features.registerGameFeature(&skyrim, {}, next, 0);
  auto contents = w.features.gameFeature<ModDataContent>();
  CHECK(contents != nullptr);
  CHECK(!updates.isEmpty() && updates.last() == contents.get());
  const auto listed = contents->getAllContents();
  CHECK(listed.size() == 3);
  if (listed.size() == 3) {
    CHECK(listed[0].id() == 0 && listed[0].name() == "a" && listed[0].icon() == "ia" &&
          !listed[0].isOnlyForFilter());
    CHECK(listed[1].id() == 1 && listed[1].isOnlyForFilter());
    CHECK(listed[2].id() == 2 && listed[2].name() == "c");
  }
  // an id the plugin didn't list is skipped
  CHECK(contents->getContentsFor(tree) == std::vector<int>{1, 0, 2});

  // removing features
  CHECK(w.features.unregisterGameFeature(next));
  CHECK(contents->getAllContents().size() == 2);
  CHECK(w.features.unregisterGameFeatures(&skyrim, typeid(ModDataContent)) == 1);
  CHECK(w.features.gameFeature<ModDataContent>() == nullptr);

  // with no host (before any instance) there is nothing to listen to
  GameFeatures alone(&w.container, nullptr);
  CHECK(!alone.featuresKnown());
}

void testPreviews()
{
  PluginContainer container;
  Preview text("text", {"txt", "ini"}, false);
  Preview images("images", {"dds"}, true);
  Preview off("off", {"bin"}, true);
  container.previews = {&off, &text, &images};
  container.disabled.insert(&off);

  PreviewGenerator generator(container);
  CHECK(generator.previewSupported("txt", false));
  CHECK(!generator.previewSupported("txt", true));  // can't read from an archive
  CHECK(generator.previewSupported("dds", true));
  CHECK(generator.previewSupported("dds", false));
  CHECK(!generator.previewSupported("bin", false));  // off
  CHECK(!generator.previewSupported("zzz", false));

  const QSize most = QGuiApplication::primaryScreen()->size() * 0.8;
  const auto text1 = [](QWidget* w) {
    std::unique_ptr<QWidget> owned(w);
    return w != nullptr ? static_cast<QLabel*>(w)->text() : QString();
  };
  QWidget* made = generator.genPreview("c:/a/B.TXT");
  CHECK(made != nullptr && made->maximumSize() == most);
  CHECK(text1(made) == "text file c:/a/B.TXT");
  CHECK(generator.genPreview("a.bin") == nullptr);
  CHECK(generator.genPreview("a.zzz") == nullptr);
  CHECK(text1(generator.genArchivePreview("abc", "x/y.DDS")) == "images data x/y.DDS abc");
  CHECK(generator.genArchivePreview("abc", "y.txt") == nullptr);
  CHECK(generator.genArchivePreview("abc", "y.bin") == nullptr);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("organizerproxy_test");

  testForwarding();
  testRunning();
  testCallbacks();
  testPluginHost();
  testChildProxies();
  testFeatureProxy();
  testGameFeatures();
  testPreviews();

  return kit::finish("organizerproxy_test");
}

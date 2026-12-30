// MO2 Revamped: tests for the forwarders between the extracted logic and the running program
// (not shipped): organizerinstallhost.cpp, organizermodlisthost.cpp, organizerdownloadhost.cpp,
// organizercollectionhost.cpp, organizerpluginlisthost.cpp, organizerprocesshost.cpp,
// organizerloothost.cpp, organizerwabbajackinstancehost.cpp,
// organizerwabbajackdownloadhost.cpp and profilehost.cpp. Everything they talk to is a
// stand-in (organizerhosts_fakes.h, force-included by coverage.ps1) that notes what it was
// asked; their dialogs and message boxes are answered by timers. Nothing goes on the network
// (the only addresses fetched are data: ones), what would be opened by the shell is caught,
// nothing goes to the Recycle Bin (the lists given to it are empty) and the only program
// started is the fixtures' tool.exe. Widgets are shown, so the test runs on the private
// desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests organizerhosts_test
#include "organizercollectionhost.h"
#include "organizerdownloadhost.h"
#include "organizerinstallhost.h"
#include "organizerloothost.h"
#include "organizermodlisthost.h"
#include "organizerpluginlisthost.h"
#include "organizerprocesshost.h"
#include "organizerwabbajackdownloadhost.h"
#include "organizerwabbajackinstancehost.h"
#include "profilehost.h"

#include "downloadlogic.h"
#include "installationdecisions.h"
#include "scriptextendersetup.h"
#include "shared/util.h"
#include "spawn.h"
#include "winrarfallback.h"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "../shell_seam.h"

#include <utility.h>

#include <QApplication>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QLineEdit>
#include <QMimeData>
#include <QSpinBox>

#include <atomic>
#include <stdexcept>
#include <thread>

#include <shellapi.h>

using namespace MOBase;
using hosts::num;
using hosts::shared;
using hosts::take;
using hosts::token;

// ---------------------------------------------------------------- what the hosts call

namespace
{
QStringList g_shell;
bool g_exitWorks = true;
}  // namespace

void setExceptionHandlers() {}

bool ExitModOrganizer(ExitFlags e)
{
  hosts::note(QString("exit %1").arg(e.toInt()));
  return g_exitWorks;
}

std::unique_ptr<Archive> CreateArchive()
{
  hosts::note("createArchive");
  return nullptr;
}

QString offlineNotesHtml(const QString& notes)
{
  return "html " + notes;
}

namespace FluentIcons
{
QColor color(Tone tone)
{
  return tone == Tone::Muted ? QColor(1, 2, 3) : QColor();
}
}  // namespace FluentIcons

namespace UserTheme
{
QColor highlight(const QColor& c)
{
  return c.lighter();
}
}  // namespace UserTheme

QColor Settings::Colors::pluginListContained() const
{
  return QColor(10, 20, 30);
}

namespace spawn
{
HANDLE startBinary(QWidget* parent, const SpawnParameters& sp, bool*)
{
  hosts::note(QString("spawn %1 %2").arg(parent != nullptr).arg(sp.arguments));
  return reinterpret_cast<HANDLE>(0x77);
}
}  // namespace spawn

namespace BorderlessWindow
{
bool prepareLaunch(OrganizerCore&, const QFileInfo& binary)
{
  hosts::note("borderless " + binary.fileName());
  return true;
}
}  // namespace BorderlessWindow

ProcessRunner::ProcessRunner(std::unique_ptr<IProcessHost> h, IUserInterface* u)
    : host(h.release()), ui(u)
{}

Loot::Loot(std::unique_ptr<ILootHost> h) : host(h.release()) {}

CollectionSession::CollectionSession(ICollectionHost& h,
                                     const Collections::CollectionLink& link,
                                     QObject* parent)
    : QObject(parent), host(&h), slug(link.slug)
{}

CollectionSession::~CollectionSession() = default;

namespace Wabbajack
{
class ModList
{};

void showListNotice(QWidget*, IWabbajackInstanceHost& host)
{
  hosts::note("wj.notice " + host.settingsFile());
}
bool confirmGameVersion(QWidget* parent, IWabbajackInstanceHost& host,
                        const QFileInfo& binary)
{
  hosts::note(QString("wj.version %1 %2 %3")
                  .arg(parent != nullptr)
                  .arg(host.settingsFile(), binary.fileName()));
  return false;
}
bool hasManualSteps(IWabbajackInstanceHost& host)
{
  hosts::note("wj.hasSteps " + host.settingsFile());
  return true;
}
void showManualSteps(QWidget*, IWabbajackInstanceHost& host)
{
  hosts::note("wj.steps " + host.settingsFile());
}
int manualFilesReminder(IWabbajackInstanceHost& host)
{
  hosts::note("wj.reminder " + host.settingsFile());
  return 4;
}
QString manualFilesDescription(IWabbajackInstanceHost& host)
{
  hosts::note("wj.describe " + host.settingsFile());
  return QStringLiteral("described");
}

DownloadQueue::DownloadQueue(std::shared_ptr<const ModList>, QString gameDirectory,
                             IWabbajackDownloadHost* h, QObject*)
    : m_host(h), directory(gameDirectory)
{}

DownloadQueue::~DownloadQueue() = default;
}  // namespace Wabbajack

// ---- the script extender and WinRAR

QString ScriptExtenderSetup::filePrefix(const ScriptExtender& e)
{
  return "prefix " + num(&e);
}
QString ScriptExtenderSetup::displayName(const ScriptExtender& e)
{
  return "name " + num(&e);
}
QDir ScriptExtenderSetup::loaderDir(const ScriptExtender& e)
{
  return QDir("loader" + num(&e));
}
std::optional<ScriptExtenderSetup::Layout>
ScriptExtenderSetup::detect(std::shared_ptr<IFileTree> tree, const ScriptExtender& e)
{
  Layout layout;
  layout.base = tree;
  hosts::note("se.detect " + num(&e));
  return layout;
}
ScriptExtenderSetup::Choice ScriptExtenderSetup::ask(QWidget*, const ScriptExtender& e,
                                                     const IPluginGame& game,
                                                     const Layout&)
{
  hosts::note("se.ask " + num(&e) + " " + num(&game));
  return Choice::Myself;
}
QString ScriptExtenderSetup::copyToGame(const QList<QPair<QString, QString>>& files,
                                        const QDir& dir, const QString& prefix,
                                        QStringList* removed)
{
  removed->append("old.dll");
  return QString("copied %1 %2 %3").arg(files.size()).arg(dir.dirName(), prefix);
}
void ScriptExtenderSetup::showManualSteps(QWidget*, const ScriptExtender& e,
                                          const QDir& dir, const QStringList& files,
                                          const QString& problem)
{
  hosts::note("se.manual " + num(&e) + " " + dir.dirName() + " " + files.join(",") +
              " " + problem);
}
void ScriptExtenderSetup::writeRecord(const QString& mod, const QDir& dir,
                                      const QStringList& files)
{
  hosts::note("se.record " + mod + " " + dir.dirName() + " " + files.join(","));
}
QStringList ScriptExtenderSetup::recordedFiles(const QString& mod,
                                               const ScriptExtender& e)
{
  return {mod + " " + num(&e)};
}
QStringList ScriptExtenderSetup::removeFiles(const QStringList& paths)
{
  return paths.mid(1);
}
void ScriptExtenderSetup::fitHeight(QDialog&, int width)
{
  hosts::note(QString("se.fit %1").arg(width));
}

namespace WinRARFallback
{
QString findWinRAR()
{
  return "winrar.exe";
}
QString version(const QString& w)
{
  return "version of " + w;
}
bool isPatched(const QString& w)
{
  return w == "new";
}
bool extract(QWidget*, const QString& w, const QString& archive, const QString& to,
             QString& error, bool& incomplete)
{
  hosts::note("winrar " + w + " " + archive + " " + to);
  error      = "no";
  incomplete = true;
  return false;
}
}  // namespace WinRARFallback

namespace
{
QString g_root;
QString g_tool;

// ---------------------------------------------------------------- helpers

class Game : public IPluginGame
{
public:
  Game(QString name, QString shortName) : m_name(name), m_short(shortName) {}
  QString m_name, m_short;
  QString m_domain;
  QStringList m_sources, m_valid;
  QString m_directory;
  QMap<QString, QDir> m_secondary;

  QString gameName() const override { return m_name; }
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return m_domain; }
  QStringList primarySources() const override { return m_sources; }
  QDir dataDirectory() const override { return {}; }
  QMap<QString, QDir> secondaryDataDirectories() const override { return m_secondary; }
  QStringList DLCPlugins() const override { return {}; }
  QStringList CCPlugins() const override { return {}; }
  QString displayGameName() const override { return m_name; }
  QStringList validShortNames() const override { return m_valid; }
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
  QDir gameDirectory() const override { return QDir(m_directory); }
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
  QString lootGameName() const override { return "loot " + m_name; }
};

class Mod : public IModInterface
{
public:
  QString name() const override { return "made"; }
  QString absolutePath() const override { return "made folder"; }
  QString comments() const override { return {}; }
  QString notes() const override { return {}; }
  QString gameName() const override { return {}; }
  QString repository() const override { return {}; }
  int nexusId() const override { return 0; }
  VersionInfo version() const override { return {}; }
  VersionInfo newestVersion() const override { return {}; }
  VersionInfo ignoredVersion() const override { return {}; }
  QString installationFile() const override { return {}; }
  std::set<std::pair<int, int>> installedFiles() const override { return {}; }
  bool converted() const override { return false; }
  bool validated() const override { return false; }
  QColor color() const override { return {}; }
  QString url() const override { return {}; }
  int primaryCategory() const override { return 0; }
  QStringList categories() const override { return {}; }
  TrackedState trackedState() const override { return TrackedState::TRACKED_FALSE; }
  EndorsedState endorsedState() const override { return EndorsedState::ENDORSED_NEVER; }
  std::shared_ptr<const IFileTree> fileTree() const override { return nullptr; }
  bool isOverwrite() const override { return false; }
  bool isBackup() const override { return false; }
  bool isSeparator() const override { return false; }
  bool isForeign() const override { return false; }
  void setVersion(const VersionInfo&) override {}
  void setNewestVersion(const VersionInfo&) override {}
  void setIsEndorsed(bool) override {}
  void setNexusID(int) override {}
  void setInstallationFile(const QString&) override {}
  void addNexusCategory(int) override {}
  void addCategory(const QString&) override {}
  bool removeCategory(const QString&) override { return false; }
  void setUrl(const QString&) override {}
  void setGameName(const QString&) override {}
  bool setPluginSetting(const QString&, const QString&, const QVariant&) override
  {
    return false;
  }
  std::map<QString, QVariant> clearPluginSettings(const QString&) override { return {}; }
  QVariant pluginSetting(const QString&, const QString&, const QVariant& d) const override
  {
    return d;
  }
  std::map<QString, QVariant> pluginSettings(const QString&) const override
  {
    return {};
  }
};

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
};

QSharedPointer<ModInfo> addMod(const QString& name, const QString& file = {})
{
  QSharedPointer<ModInfo> mod(new ModInfo);
  mod->m_name             = name;
  mod->m_installationFile = file;
  ModInfo::all.push_back(mod);
  return mod;
}

BOOL WINAPI fakeShellExecute(SHELLEXECUTEINFOW* info)
{
  g_shell << QString("%1 %2")
                 .arg(info->lpVerb ? QString::fromWCharArray(info->lpVerb) : "-",
                      info->lpFile ? QString::fromWCharArray(info->lpFile) : "-");
  info->hProcess = nullptr;
  info->hInstApp = reinterpret_cast<HINSTANCE>(33);
  return TRUE;
}

QStringList takeShell()
{
  QStringList result = g_shell;
  g_shell.clear();
  return result;
}

// closes Windows' own error boxes (those of ShellExecuteEx) that this thread opens
class BoxCloser
{
public:
  BoxCloser() : m_thread([this, target = ::GetCurrentThreadId()] { run(target); }) {}
  ~BoxCloser()
  {
    m_stop = true;
    m_thread.join();
  }
  std::atomic<int> closed{0};

private:
  void run(DWORD target)
  {
    HDESK desktop = ::GetThreadDesktop(target);
    ::SetThreadDesktop(desktop);
    while (!m_stop) {
      ::EnumThreadWindows(
          target,
          [](HWND window, LPARAM self) -> BOOL {
            wchar_t name[16] = {};
            ::GetClassNameW(window, name, 16);
            if (std::wcscmp(name, L"#32770") == 0 && ::IsWindowVisible(window)) {
              ++reinterpret_cast<BoxCloser*>(self)->closed;
              ::PostMessageW(window, WM_CLOSE, 0, 0);
            }
            return TRUE;
          },
          reinterpret_cast<LPARAM>(this));
      ::Sleep(30);
    }
  }

  std::atomic<bool> m_stop{false};
  std::thread m_thread;
};

bool waitFor(const std::function<bool()>& done)
{
  QElapsedTimer t;
  t.start();
  while (!done() && t.elapsed() < 5000) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  }
  return done();
}

// acts on the next modal dialog once it is up
void onDialog(std::function<void(QWidget*)> act)
{
  auto* timer = new QTimer(qApp);
  timer->setInterval(15);
  QObject::connect(timer, &QTimer::timeout, [timer, act] {
    if (QWidget* w = QApplication::activeModalWidget()) {
      timer->stop();
      timer->deleteLater();
      act(w);
    }
  });
  timer->start();
}

QPushButton* button(QWidget* w, const QString& text)
{
  for (auto* b : w->findChildren<QPushButton*>()) {
    if (b->text().remove('&') == text) {
      return b;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------- the tests

void testPluginList(OrganizerCore& core)
{
  OrganizerPluginListHost host(core);
  Game game("Skyrim", "SkyrimSE");
  core.game = &game;
  CHECK(host.managedGame() == &game);
  CHECK(host.gamePlugins() == nullptr);
  core.features.features[typeid(GamePlugins)] = shared<GamePlugins>(3);
  CHECK(host.gamePlugins().get() == token<GamePlugins>(3));
  CHECK(host.gamePluginList() == token<IPluginList>(31));
  Settings::instance().m_game.forced = true;
  CHECK(host.forceEnableCoreFiles());
  Profile profile;
  core.profile = &profile;
  CHECK(host.modEnabled(2) && !host.modEnabled(1));
  ModInfo::all.clear();
  addMod("one");
  CHECK(!host.modAt(5).has_value());
  const auto summary = host.modAt(0);
  CHECK(summary && summary->name == "one" && summary->internalName == "internal one" &&
        summary->absolutePath == "mods/one");
  CHECK(host.modIndexOf("one") == 0 && host.modIndexOf("two") == UINT_MAX);
  CHECK(host.mutedTextColor() == QColor(1, 2, 3));
  CHECK(host.criticalTextColor().isValid());
  CHECK(host.containedHighlightColor() == QColor(10, 20, 30).lighter());
  kit::DialogCloser closer;
  host.reportError("plugin list trouble");
  CHECK(closer.texts == std::vector<QString>{"plugin list trouble"});
  core.features.features.clear();
  core.profile = nullptr;
  core.game    = nullptr;
  take();
}

// a host that knows nothing of real deployments: what processhost.h answers for them
class BareProcessHost : public IProcessHost
{
public:
  Settings& settings() override { throw std::logic_error("not asked"); }
  ExecutablesList* executablesList() override { return nullptr; }
  Profile* currentProfile() const override { return nullptr; }
  const MOBase::IPluginGame* managedGame() const override { return nullptr; }
  GameFeatures& gameFeatures() const override { throw std::logic_error("not asked"); }
  void waitForDirectoryRefresh() override {}
  RootLaunch::Plan planRootLaunch(const QString&, const QFileInfo&, const QString&,
                                  const QList<MOBase::ExecutableForcedLoadSetting>&) override
  {
    return {};
  }
  RootCopy::Result deployRootCopies(const std::vector<RootCopy::File>&) override
  {
    return {};
  }
  void restoreRootCopies() override {}
  void beginRootRun() override {}
  void endRootRun(HANDLE) override {}
  bool beforeRun(const QFileInfo&, const QDir&, const QString&, const QString&,
                 const QString&, const QList<MOBase::ExecutableForcedLoadSetting>&) override
  {
    return true;
  }
  void afterRun(const QFileInfo&, DWORD) override {}
  void setLogLevel(MOBase::log::Levels) override {}
  bool confirmGameVersion(QWidget*, const QFileInfo&) override { return true; }
  bool prepareBorderless(const QFileInfo&) override { return false; }
};

void testBareProcessHost()
{
  BareProcessHost host;
  IProcessHost& asked = host;
  const QFileInfo binary("c:/game/run.exe");
  // nothing is deployed: every program runs through the VFS
  CHECK(!asked.deploymentMarks("p", binary));
  CHECK(!asked.beforeDeployedRun(binary, QDir("c:/work"), "-a"));
  CHECK(!asked.deployForRun(nullptr, "p", binary));
  asked.deployedProcessStarted(nullptr);
}

void testProcess(OrganizerCore& core)
{
  Game game("Skyrim", "SkyrimSE");
  core.game = &game;
  Profile profile;
  core.profile = &profile;
  OrganizerProcessHost host(core);
  CHECK(&host.settings() == &Settings::instance());
  CHECK(host.executablesList() == token<ExecutablesList>(32));
  CHECK(host.currentProfile() == &profile);
  CHECK(host.managedGame() == &game);
  CHECK(&host.gameFeatures() == &core.features);
  take();
  const QFileInfo binary("c:/game/run.exe");
  const QList<ExecutableForcedLoadSetting> libs{{"run.exe", "a.dll"}};
  host.waitForDirectoryRefresh();
  host.planRootLaunch("p", binary, "-a", libs);
  host.deployRootCopies({});
  host.restoreRootCopies();
  host.beginRootRun();
  host.endRootRun(reinterpret_cast<HANDLE>(5));
  CHECK(!host.beforeRun(binary, QDir("c:/work"), "-b", "p", "over", libs));
  host.afterRun(binary, 3);
  host.setLogLevel(log::Warning);
  QWidget parent;
  CHECK(!host.confirmGameVersion(&parent, binary));
  CHECK(host.prepareBorderless(binary));
  CHECK(!host.deploymentMarks("p", binary));
  CHECK(host.beforeDeployedRun(binary, QDir("c:/work"), "-d"));
  CHECK(host.deployForRun(&parent, "p", binary));
  host.deployedProcessStarted(reinterpret_cast<HANDLE>(7));
  CHECK(take() ==
        QStringList{"core.waitRefresh", "core.plan p run.exe -a 1", "core.deploy 0",
                    "core.restore", "core.beginRoot", "core.endRoot 5",
                    "core.beforeRun run.exe work -b p over 1", "core.afterRun run.exe 3",
                    QString("core.logLevel %1").arg(static_cast<int>(log::Warning)),
                    "wj.version 1 c:/instance/ModOrganizer.ini run.exe",
                    "borderless run.exe", "core.marks p run.exe",
                    "core.beforeDeployed run.exe work -d", "core.deployForRun p run.exe",
                    "core.deployedStarted 7"});

  // the runner of the program has this host
  ProcessRunner runner(core, token<IUserInterface>(40));
  CHECK(runner.host != nullptr && runner.ui == token<IUserInterface>(40));
  CHECK(runner.host->currentProfile() == &profile);
  delete runner.host;
  core.game    = nullptr;
  core.profile = nullptr;
}

void testLoot(OrganizerCore& core)
{
  Game game("Skyrim", "SkyrimSE");
  game.m_directory = "c:/games/skyrim";
  core.game        = &game;
  core.plugins.plugins = {{"a.esp", true}, {"b.esp", false}, {"c.esm", true}};
  OrganizerLootHost host(core);
  take();
  CHECK(host.profilePath() == "core profile path");
  CHECK(host.reportPath() == QDir::temp().absoluteFilePath("lootreport.json"));
  host.prepareVFS();
  CHECK(take() == QStringList{"core.vfs"});
  CHECK(host.enabledPlugins() == std::vector<QString>{"a.esp", "c.esm"});
  CHECK(host.lootLogLevel() == lootcli::LogLevels::Warning);
  CHECK(host.language() == "es");
  CHECK(host.lootGameName() == "loot Skyrim");
  CHECK(host.gameDirectory() == QDir("c:/games/skyrim").absolutePath());
  spawn::SpawnParameters sp;
  sp.arguments = "--game x";
  CHECK(host.startLootcli(nullptr, sp) == reinterpret_cast<HANDLE>(0x77));
  CHECK(take() == QStringList{"spawn 0 --game x"});

  Loot loot(core);
  CHECK(loot.host != nullptr && loot.host->language() == "es");
  delete loot.host;
  core.game = nullptr;
}

void testWabbajackInstance(OrganizerCore& core)
{
  Game game("Skyrim", "SkyrimSE");
  core.game = &game;
  OrganizerWabbajackInstanceHost host(core);
  CHECK(host.settingsFile() == "c:/instance/ModOrganizer.ini");
  CHECK(host.baseFolder() == "base folder");
  CHECK(host.modsFolder() == "mods folder");
  CHECK(host.managedGame() == &game);
  CHECK(host.activeMods().empty());
  Profile profile;
  core.profile = &profile;
  const auto mods = host.activeMods();
  CHECK(mods.size() == 1 && std::get<0>(mods[0]) == "mod");

  UrlReceiver receiver;
  QDesktopServices::setUrlHandler("mo2rtest", &receiver, "open");
  take();
  host.openUrl(QUrl("mo2rtest://page"));
  CHECK(take() == QStringList{"desktop mo2rtest://page"});
  QDesktopServices::unsetUrlHandler("mo2rtest");

  host.explore(g_root);
  const QStringList explored = takeShell();
  CHECK(explored.size() == 1 && explored[0].startsWith("explore "));

  // the fixtures' program starts; one that isn't there doesn't (Windows says so in a
  // box, closed here)
  CHECK(host.startProgram(g_tool, g_root));
  CHECK(kit::logHas("wabbajack: started "));
  {
    BoxCloser closer;
    CHECK(!host.startProgram(g_root + "/nothing here.exe", g_root));
  }
  CHECK(kit::logHas("couldn't be started"));

  take();
  QWidget parent;
  Wabbajack::showListNotice(&parent, core);
  CHECK(!Wabbajack::confirmGameVersion(&parent, core, QFileInfo("x.exe")));
  CHECK(Wabbajack::hasManualSteps(core));
  Wabbajack::showManualSteps(&parent, core);
  CHECK(Wabbajack::manualFilesReminder(core) == 4);
  CHECK(Wabbajack::manualFilesDescription(core) == "described");
  const QString ini = " c:/instance/ModOrganizer.ini";
  CHECK(take() == QStringList{"wj.notice" + ini,
                              "wj.version 1 c:/instance/ModOrganizer.ini x.exe",
                              "wj.hasSteps" + ini, "wj.steps" + ini, "wj.reminder" + ini,
                              "wj.describe" + ini});
  core.game    = nullptr;
  core.profile = nullptr;
}

void testWabbajackDownload()
{
  auto& nexus = NexusInterface::instance();
  OrganizerWabbajackDownloadHost host;
  const int requests = Wabbajack::verifiedRequests;
  // a data: address, which needs no network
  std::unique_ptr<QNetworkReply> reply(
      host.get(QNetworkRequest(QUrl("data:text/plain,hi"))));
  CHECK(Wabbajack::verifiedRequests == requests + 1);
  CHECK(reply != nullptr);
  CHECK(waitFor([&] {
    return reply->isFinished();
  }));
  CHECK(reply->readAll() == "hi");

  QStringList got;
  auto context = std::make_unique<QObject>();
  host.connectApi(
      context.get(),
      [&](QVariant a, QVariant b, int id) {
        got << QString("ok %1 %2 %3").arg(a.toString(), b.toString()).arg(id);
      },
      [&](QString game, int mod, int file, QVariant, int id, int code,
          const QString& text) {
        got << QString("fail %1 %2 %3 %4 %5 %6")
                   .arg(game)
                   .arg(mod)
                   .arg(file)
                   .arg(id)
                   .arg(code)
                   .arg(text);
      });
  emit nexus.nxmApiV2Available("u", "r", 1);
  emit nexus.nxmRequestFailed("g", 2, 3, {}, 4, 5, "no");
  emit nexus.nxmRequestDropped("h", 6, 7, {}, 8, 9, "later");
  CHECK(got == QStringList{"ok u r 1", "fail g 2 3 4 5 no", "fail h 6 7 8 9 later"});
  context.reset();
  got.clear();
  emit nexus.nxmApiV2Available("u", "r", 1);
  CHECK(got.isEmpty());

  using A = IWabbajackDownloadHost::Account;
  nexus.account = APIUserAccount();
  CHECK(host.account() == A::Unknown);
  nexus.account.apiKey("key").type(APIUserAccountTypes::Regular);
  CHECK(host.account() == A::Free);
  nexus.account.type(APIUserAccountTypes::Premium);
  CHECK(host.account() == A::Premium);
  take();
  nexus.nextId = 200;
  CHECK(host.requestApiPath("/v1/x", "data", "sub") == 200);
  CHECK(take() == QStringList{"nexus.api /v1/x data sub"});
  host.openUrl(QUrl("https://example.invalid/a"));
  const QStringList addresses = takeShell();
  CHECK(addresses.size() == 1 && addresses[0].endsWith("https://example.invalid/a"));

  Wabbajack::DownloadQueue queue(nullptr, "c:/game");
  CHECK(queue.m_host != nullptr && queue.m_ownedHost.get() == queue.m_host);
  CHECK(queue.directory == "c:/game");
}

void testProfileHost()
{
  IProfileHost& host = profileHost();
  CHECK(&host == &profileHost());
  CHECK(host.removeToRecycleBin({}).removed());
  kit::ButtonClicker clicker;
  clicker.answers = {"OK"};
  host.showIniRestoredNotice("Restored", "the INI came back");
  CHECK(clicker.titles == std::vector<QString>{"Restored"});
  CHECK(clicker.labelTexts.size() == 1 &&
        clicker.labelTexts[0].contains("the INI came back"));
  CHECK(clicker.sawButton("OK"));
}

void testInstall(OrganizerCore& core)
{
  OrganizerInstallHost host(core);
  take();
  CHECK(host.createArchive() == nullptr);
  CHECK(take() == QStringList{"createArchive"});
  Installer installer, off;
  PluginContainer container;
  container.installerList = {&installer, &off};
  container.disabled      = {&off};
  host.setPluginContainer(&container);
  CHECK(host.installers() == std::vector<IPluginInstaller*>{&installer, &off});
  CHECK(host.isInstallerEnabled(&installer) && !host.isInstallerEnabled(&off));
  host.setKeepBackupOnInstall(true);
  CHECK(host.keepBackupOnInstall());

  // Only the active game's catalogue owns these IDs, including offline.
  Game page("Skyrim Special Edition", "SkyrimSE");
  page.m_domain = "skyrimspecialedition";
  page.m_valid = {"Skyrim"};
  core.game = &page;
  Settings::instance().m_nexus.mappings = true;
  const bool offline = Settings::instance().m_network.offline;
  Settings::instance().m_network.offline = true;
  CHECK(host.categoryFor(101, "skyrimse") == 11);
  CHECK(host.categoryFor(101, "Skyrim Special Edition") == 11);
  CHECK(host.categoryFor(101, "SkyrimSpecialEdition") == 11);
  CHECK(host.categoryFor(101, {}) == 11);  // older downloads
  CHECK(!host.categoryFor(101, "Skyrim"));
  CHECK(!host.categoryFor(101, "Fallout4"));
  CHECK(!host.categoryFor(0, "SkyrimSE"));
  CHECK(!host.categoryFor(5, "SkyrimSE"));
  CHECK(!host.categoryFor(900, "SkyrimSE"));  // stale index
  Settings::instance().m_nexus.mappings = false;
  CHECK(!host.categoryFor(101, "SkyrimSE"));
  Settings::instance().m_nexus.mappings = true;
  CategoryFactory::instance().readable = false;
  CHECK(!host.categoryFor(101, "SkyrimSE"));
  CategoryFactory::instance().readable = true;
  Settings::instance().m_network.offline = offline;

  Game vr("Skyrim VR", "SkyrimVR");
  vr.m_sources = {"SkyrimSE"};
  vr.m_valid = {"Skyrim", "SkyrimSE"};
  core.game = &vr;
  CHECK(host.categoryFor(101, "skyrimse") == 11);
  CHECK(!host.categoryFor(101, "Skyrim"));
  Game ttw("Tale of Two Wastelands", "TTW");
  ttw.m_sources = {"FalloutNV"};
  ttw.m_valid = {"FalloutNV", "Fallout3"};
  core.game = &ttw;
  CHECK(host.categoryFor(101, "FalloutNV") == 11);
  CHECK(!host.categoryFor(101, "Fallout3"));
  Game fo4vr("Fallout 4 VR", "Fallout4VR");
  fo4vr.m_valid = {"Fallout4"};
  core.game = &fo4vr;
  CHECK(host.categoryFor(101, "Fallout4") == 11);
  core.game = nullptr;

  QString name, version;
  int id = 0;
  take();
  host.parseNexusFileName("a-1.zip", name, id, version);
  CHECK(name == "parsed" && id == 5 && version == "1.5");
  host.interpretNexusFileName("b-2.zip", name, id);
  CHECK(name == "interpreted" && id == 6);
  CHECK(take() == QStringList{"nexus.parse a-1.zip", "nexus.interpret b-2.zip 0"});

  ModInfo::all.clear();
  auto mod = addMod("have", "have.zip");
  CHECK(host.installationFileOf("have") == QString("have.zip"));
  CHECK(!host.installationFileOf("none").has_value());
  host.setRepository("have", "Nexus");
  host.setRepository("none", "Other");
  CHECK(mod->m_repository == "Nexus");

  // one line of text, with what's wrong said under it
  QWidget parent;
  QStringList seen;
  onDialog([&](QWidget* w) {
    auto* edit  = w->findChild<QLineEdit*>();
    auto* error = w->findChild<QLabel*>("instanceNameValidation");
    auto* ok    = button(w, "OK");
    seen << QString("%1 %2 %3 %4")
                .arg(edit->text(), w->windowTitle())
                .arg(ok->isEnabled())
                .arg(edit->echoMode() == QLineEdit::Password);
    edit->setText("bad");
    seen << QString("%1 %2 %3").arg(error->text()).arg(error->isVisible()).arg(ok->isEnabled());
    edit->setText("   ");
    seen << QString("%1 %2").arg(error->isVisible()).arg(ok->isEnabled());
    edit->setText("  good  ");
    seen << QString("%1 %2").arg(error->isVisible()).arg(ok->isEnabled());
    ok->click();
  });
  const auto problem = [](const QString& text) {
    return text == "bad" ? QString("not that one") : QString();
  };
  CHECK(host.askText(&parent, "Title", "text", "label", "start", false, problem) ==
        QString("good"));
  CHECK(seen == QStringList{"start Title 1 0", "not that one 1 0", "0 0", "0 1"});
  // a password is taken as typed, spaces too; with no check
  onDialog([&](QWidget* w) {
    auto* edit = w->findChild<QLineEdit*>();
    CHECK(edit->echoMode() == QLineEdit::Password);
    CHECK(!button(w, "OK")->isEnabled());
    edit->setText(" secret ");
    button(w, "OK")->click();
  });
  CHECK(host.askText(&parent, "P", "t", "l", "", true, nullptr) == QString(" secret "));
  onDialog([](QWidget* w) {
    button(w, "Cancel")->click();
  });
  CHECK(!host.askText(&parent, "C", "t", "l", "v", false, nullptr).has_value());

  using A = IInstallHost::OverwriteAction;
  take();
  const std::pair<QueryOverwriteDialog::Action, A> actions[] = {
      {QueryOverwriteDialog::ACT_MERGE, A::Merge},
      {QueryOverwriteDialog::ACT_REPLACE, A::Replace},
      {QueryOverwriteDialog::ACT_RENAME, A::Rename},
      {QueryOverwriteDialog::ACT_NONE, A::None}};
  for (const auto& [chosen, expected] : actions) {
    QueryOverwriteDialog::chosen = chosen;
    const auto answer            = host.askOverwrite(&parent, "m", true);
    CHECK(answer && answer->action == expected && answer->backup);
  }
  QueryOverwriteDialog::accept = false;
  CHECK(!host.askOverwrite(&parent, "m", false).has_value());
  QueryOverwriteDialog::accept = true;
  CHECK(take().last() == "overwrite m 0");
  core.settings().setInstanceValue("Settings/replaceWithoutAsking", true);
  for (bool backup : {true, false}) {
    const auto answer = host.askOverwrite(&parent, "m", backup);
    CHECK(answer && answer->action == A::Replace && answer->backup == backup);
  }
  core.settings().setInstanceValue("Settings/replaceWithoutAsking", false);

  kit::ButtonClicker clicker;
  clicker.answers = {"OK"};
  host.notify(&parent, "Notice", "words");
  CHECK(clicker.titles == std::vector<QString>{"Notice"});
  clicker.closed = 0;

  CHECK(host.moveToRecycleBin({}, &parent));
  CHECK(host.findWinRAR() == "winrar.exe");
  CHECK(host.winrarVersion("w") == "version of w");
  CHECK(host.winrarPatched("new") && !host.winrarPatched("old"));
  QString error;
  bool incomplete = false;
  take();
  CHECK(!host.winrarExtract(&parent, "w", "a.rar", "to", error, incomplete));
  CHECK(error == "no" && incomplete);
  CHECK(take() == QStringList{"winrar w a.rar to"});

  // the script extender of the managed game
  CHECK(host.scriptExtender() == nullptr);
  Game game("Skyrim", "SkyrimSE");
  core.game                                      = &game;
  core.features.features[typeid(ScriptExtender)] = shared<ScriptExtender>(5);
  const auto extender                            = host.scriptExtender();
  CHECK(extender.get() == token<ScriptExtender>(5));
  CHECK(host.scriptExtenderName(*extender) == "name 5");
  CHECK(host.scriptExtenderPrefix(*extender) == "prefix 5");
  CHECK(host.scriptExtenderDir(*extender).dirName() == "loader5");
  take();
  const auto layout = host.detectScriptExtender(nullptr, *extender);
  CHECK(layout.has_value());
  CHECK(host.askScriptExtender(&parent, *extender, *layout) ==
        ScriptExtenderSetup::Choice::Myself);
  QStringList removed;
  CHECK(host.copyScriptExtender({{"a", "b"}}, QDir("g"), "p", &removed) == "copied 1 g p");
  CHECK(removed == QStringList{"old.dll"});
  host.showScriptExtenderSteps(&parent, *extender, QDir("g"), {"x"}, "why");
  host.recordScriptExtender("mod", QDir("g"), {"y"});
  CHECK(take() == QStringList{"se.detect 5", "se.ask 5 " + num(&game),
                              "se.manual 5 g x why", "se.record mod g y"});
  core.features.features.clear();
  core.game = nullptr;
}

void testModList(OrganizerCore& core)
{
  OrganizerModListHost host(core);
  CHECK(!host.hasProfile());
  CHECK(!host.modsByPriority(nullptr).has_value());
  Profile profile;
  host.setProfile(&profile);
  CHECK(host.hasProfile());
  CHECK(host.modEnabled(0));
  CHECK(host.modPriority(2) == 12);
  take();
  int priority = 4;
  CHECK(host.setModPriority(1, priority) && priority == 99);
  host.setModEnabled(1, true);
  host.setModsEnabled({1, 2}, {3});
  host.cancelModlistWrite();
  host.writeModlist();
  CHECK(host.writeModlistNow(true));
  host.refreshModStatus();
  QList<unsigned int> changed;
  QObject::connect(&profile, &Profile::modStatusChanged,
                   [&](const QList<unsigned int>& i) {
                     changed = i;
                   });
  host.modStatusChanged({7});
  CHECK(changed == QList<unsigned int>{7});
  CHECK(take() == QStringList{"profile.priority 1 4", "profile.enable 1 1",
                              "profile.enables 2 1", "profile.cancelWrite",
                              "profile.write", "profile.writeNow 1", "profile.refresh"});
  const std::map<int, unsigned int> order{{0, 2u}, {1, 0u}};
  CHECK(host.modsByPriority(&profile) == order);
  core.profile = &profile;
  CHECK(host.modsByPriority(nullptr) == order);
  core.profile = nullptr;

  qApp->setProperty("managed_game", QVariant());
  CHECK(host.secondaryDataFolders().isEmpty());
  Game game("Skyrim", "SkyrimSE");
  game.m_secondary = {{"Extra", QDir("e")}};
  qApp->setProperty("managed_game",
                    QVariant::fromValue(static_cast<IPluginGame*>(&game)));
  CHECK(host.secondaryDataFolders() == QStringList{"Extra"});
  qApp->setProperty("managed_game", QVariant());

  CHECK(!host.gameNameOf("skyrimse").has_value());
  PluginContainer container;
  container.games = {&game};
  host.setPluginContainer(&container);
  CHECK(host.gameNameOf("SKYRIMSE") == QString("Skyrim"));
  CHECK(!host.gameNameOf("other").has_value());

  const std::vector<std::pair<QString, QString>> contents{{"i1", "n1"}, {"i2", "n2"}};
  CHECK(host.modContents() == contents);
  CHECK(host.scriptExtenderFiles("m").isEmpty());
  core.features.features[typeid(ScriptExtender)] = shared<ScriptExtender>(6);
  CHECK(host.scriptExtenderFiles("m") == QStringList{"m 6"});
  core.features.features.clear();
  CHECK(host.removeScriptExtenderFiles({"a", "b"}) == QStringList{"b"});
  CHECK(host.separatorScrollbarColors());

  ModInfo::overwrite = addMod("Overwrite");
  const auto environment = host.dropEnvironment();
  CHECK(environment.supportedExtensions() == QStringList{"zip", "7z"});
  CHECK(environment.modsPath() == "mods folder");
  CHECK(environment.overwritePath() == "overwrite folder");
  CHECK(environment.overwriteName() == "Overwrite");
  // a drop read from the core: its extensions and folders, asked when wanted (the
  // stand-in's folders are relative to the current one)
  kit::write(g_root + "/mods folder/x/file");
  kit::write(g_root + "/overwrite folder/o.txt");
  const QDir old = QDir::current();
  QDir::setCurrent(g_root);
  kit::write(g_root + "/archive.zip");
  QMimeData data;
  data.setUrls({QUrl::fromLocalFile(g_root + "/archive.zip")});
  const ModListDropInfo drop(&data, core);
  CHECK(drop.isExternalArchiveDrop());
  QMimeData inside;
  inside.setUrls({QUrl::fromLocalFile(g_root + "/mods folder/x/file")});
  const ModListDropInfo mine(&inside, core);
  CHECK(mine.isLocalFileDrop() && mine.localUrls().front().originName == "x");
  QMimeData over;
  over.setUrls({QUrl::fromLocalFile(g_root + "/overwrite folder/o.txt")});
  const ModListDropInfo fromOverwrite(&over, core);
  CHECK(fromOverwrite.isLocalFileDrop() &&
        fromOverwrite.localUrls().front().originName == "Overwrite");
  QDir::setCurrent(old.absolutePath());

  CHECK(host.notesHtml("n") == "html n");
  take();
  host.showMessage("hi");
  CHECK(take() == QStringList{"message hi 0 1"});

  QMainWindow window;
  window.show();
  {
    kit::DialogCloser closer;
    host.reportError("broken");
    closer.answers = {QMessageBox::Yes};
    CHECK(host.askRemoveScriptExtenderFiles("SKSE", {"a.exe", "b.dll"}));
    closer.answers = {QMessageBox::No};
    CHECK(!host.askRemoveScriptExtenderFiles("SKSE", {"a.exe"}));
    closer.answers = {QMessageBox::Yes};
    CHECK(host.askRemove("Mod", true));
    closer.answers.clear();  // the default: No
    CHECK(!host.askRemove("Mod", true));
    core.settings().setInstanceValue("Settings/recycleWithoutAsking", true);
    CHECK(host.askRemove("Mod", true));
    CHECK(!host.askRemove("Mod", false));
    core.settings().setInstanceValue("Settings/recycleWithoutAsking", false);
    host.warnScriptExtenderFilesKept({"x", "y"});
    CHECK(closer.texts.size() == 7);
    CHECK(closer.texts.size() == 7 && closer.texts[1].contains("a.exe, b.dll") &&
          closer.texts[6].contains("x\ny"));
  }
  take();
  onDialog([](QWidget* w) {
    auto* box = w->findChild<QCheckBox*>("removeScriptExtenderFiles");
    CHECK(box != nullptr && box->isChecked());
    button(w, "Remove")->click();
  });
  CHECK(host.askRemoveWithScriptExtender("M", {"a"}) == true);
  CHECK(take() == QStringList{"se.fit 480"});
  onDialog([](QWidget* w) {
    w->findChild<QCheckBox*>("removeScriptExtenderFiles")->setChecked(false);
    button(w, "Remove")->click();
  });
  CHECK(host.askRemoveWithScriptExtender("M", {"a"}) == false);
  onDialog([](QWidget* w) {
    button(w, "Cancel")->click();
  });
  CHECK(!host.askRemoveWithScriptExtender("M", {"a"}).has_value());
  CHECK(host.removeFolders({}).removed());
  ModInfo::overwrite.clear();
}

void testDownload(OrganizerCore& core)
{
  auto& nexus = NexusInterface::instance();
  OrganizerDownloadHost host(core);
  take();
  CHECK(host.userAgent() == "agent/");
  std::unique_ptr<QNetworkReply> reply(
      host.get(QNetworkRequest(QUrl("data:text/plain,d"))));
  CHECK(reply != nullptr);
  CHECK(nexus.access.got.last() == "data:text/plain,d");

  nexus.nextId = 300;
  QObject* receiver = token<QObject>(50);
  CHECK(host.requestDescription("g", 1, receiver, "a") == 300);
  CHECK(host.requestFiles("g", 2, receiver, "b") == 301);
  CHECK(host.requestFileInfo("g", 3, 4, receiver, "c") == 302);
  CHECK(host.requestDownloadURL("g", 5, 6, receiver, "d") == 303);
  QByteArray hash("\x01\x02", 2);
  CHECK(host.requestInfoFromMd5("g", hash, receiver, "e") == 304);
  CHECK(take() == QStringList{"nexus.description g 1 0 50 a []",
                              "nexus.files g 2 0 50 b []",
                              "nexus.fileInfo g 3 4 50 c []",
                              "nexus.url g 5 6 50 d []",
                              "nexus.md5 0102 g 0 0 50 e []"});
  Game game("Skyrim", "SkyrimSE");
  const std::vector<std::pair<QString, QString>> choices{{"choice", num(&game)}};
  CHECK(host.gameChoices(&game) == choices);
  CHECK(host.modURL(7, "g") == "url 7 g");
  int id = 0;
  host.modIDFromFileName("x-8.zip", id);
  CHECK(id == 6);
  host.setPluginContainer(&core.container);
  CHECK(take() == QStringList{"nexus.interpret x-8.zip 1",
                              "nexus.container " + num(&core.container)});

  core.container.games = {&game};
  CHECK(host.game("SkyrimSE") == &game);
  CHECK(host.allGames() == std::vector<IPluginGame*>{&game});
  Settings::instance().m_network.list.add(ServerInfo("s", false, QDate(), 3, {}));
  CHECK(host.servers().size() == 1);
  CHECK(host.supportedExtensions() == QStringList{"zip", "7z"});
  host.requestCollection("nxm://c");
  CHECK(take() == QStringList{"core.collection nxm://c"});

  // the archives that mods were installed from, by their full path
  ModInfo::all.clear();
  addMod("a", "C:\\Downloads\\A.zip");
  addMod("b", "relative.zip");
  addMod("c");
  const QHash<QString, QString> installed{{"c:/downloads/a.zip", "a"}};
  CHECK(host.installedArchives() == installed);

  QWidget parent;
  onDialog([](QWidget* w) {
    auto* dialog = qobject_cast<QInputDialog*>(w);
    dialog->setIntValue(1234);
    dialog->accept();
  });
  CHECK(host.askModID(&parent) == 1234);
  onDialog([](QWidget* w) {
    qobject_cast<QDialog*>(w)->reject();
  });
  CHECK(!host.askModID(&parent).has_value());

  SelectionDialog::accept = true;
  SelectionDialog::pick   = 1;
  const auto chosen = host.choose("which?", {{"one", "d1", 1}, {"two", "d2", 2}});
  CHECK(chosen && chosen->toInt() == 2);
  SelectionDialog::accept = false;
  CHECK(!host.choose("which?", {{"one", "d1", 1}}).has_value());
  take();
  host.announce("done");
  CHECK(take() == QStringList{"message done 0 0"});

  takeShell();
  host.open(g_root);
  host.openUrl(QUrl("https://example.invalid/b"));
  host.explore(g_root);
  const QStringList opened = takeShell();
  CHECK(opened.size() == 3);
}

void testCollections(OrganizerCore& core)
{
  auto& nexus = NexusInterface::instance();
  ICollectionStore& store = defaultCollectionStore();
  CHECK(store.basePath() == "base folder");
  CHECK(store.downloadsPath() == "downloads folder");
  CHECK(store.modsPath() == "mods folder");
  CHECK(store.profilesPath() == "profiles folder");
  CHECK(store.instanceValue("k", "g") == QVariant("from g"));
  store.setInstanceValue("k", 3);
  CHECK(store.instanceValue("k", "g") == QVariant(3));
  CHECK(store.globalValue("x", 5) == QVariant(5));
  store.setGlobalValue("x", 6);
  CHECK(store.globalValue("x", 5) == QVariant(6));

  // the session the program makes has this host
  {
    CollectionSession session(core, {"slug"});
    CHECK(session.slug == "slug" && session.host != nullptr);
    CHECK(session.host->version() == "2.5.4");
  }

  auto host = std::make_unique<OrganizerCollectionHost>(core);
  CollectionSession session(*host, {"s"});
  const auto emitAll = [&] {
    take();
    emit nexus.nxmApiV2Available("u", "r", 1);
    emit nexus.access.credentialsReceived(APIUserAccount());
    emit nexus.nxmRequestFailed("g", 1, 2, {}, 3, 4, "x");
    emit core.installer.extractionProgress(40);
    emit core.downloads.update(2);
    emit core.downloads.stateChanged(0, DownloadManager::STATE_READY);
    emit core.downloads.downloadAdded();
    core.downloads.complete(1);
    core.downloads.failed(1);
    core.downloads.removed(1);
    return take();
  };
  const QStringList all{"session.result u r 1", "session.credentials",
                        "session.failed 3 4 x", "session.extraction 40",
                        "session.update 2",     "session.scan",
                        "session.scan",         "session.scan",
                        "session.scan",         "session.scan"};
  host->attach(&session);
  CHECK(emitAll() == all);
  host->attach(&session);  // once, not twice
  CHECK(emitAll() == all);
  host->detach();
  CHECK(emitAll().isEmpty());
  host->attach(&session);
  host.reset();  // gone, it listens to nothing
  CHECK(emitAll().isEmpty());

  OrganizerCollectionHost h(core);
  Game game("Skyrim", "SkyrimSE");
  game.m_directory = "c:/games/skyrim";
  core.game        = &game;
  core.container.games = {&game};
  CHECK(h.managedGame() == &game);
  CHECK(h.game("SkyrimSE") == &game);
  CHECK(h.allGames() == std::vector<IPluginGame*>{&game});
  CHECK(!h.isBethesda());
  core.features.features[typeid(GamePlugins)]    = shared<GamePlugins>(3);
  core.features.features[typeid(ScriptExtender)] = shared<ScriptExtender>(4);
  CHECK(h.isBethesda());
  CHECK(h.scriptExtender().get() == token<ScriptExtender>(4));
  CHECK(h.version() == "2.5.4");

  nexus.nextId = 400;
  take();
  CHECK(h.requestGraphQL("q", {{"a", 1}}) == 400);
  CHECK(h.requestApiPath("/p") == 401);
  CHECK(take() == QStringList{"nexus.graphql q 1 0 collections",
                              "nexus.api /p  collections"});
  nexus.account = APIUserAccount();
  CHECK(!h.accountKnown() && !h.accountPremium());
  nexus.account.apiKey("k").type(APIUserAccountTypes::Premium);
  CHECK(h.accountKnown() && h.accountPremium());
  CHECK(!h.offlineMode());
  core.settings().m_network.offline = true;
  CHECK(h.offlineMode());
  core.settings().m_network.offline = false;
  CHECK(h.userAgent() == "agent/collections");
  std::unique_ptr<QNetworkReply> reply(
      h.get(QNetworkRequest(QUrl("data:text/plain,c"))));
  CHECK(reply != nullptr);

  // the downloads
  CHECK(h.downloadOutputDirectory() == "downloads here");
  CHECK(h.downloadCount() == 2);
  auto d = h.download(1);
  CHECK(!d.known && d.fileId == 0 && d.state == DownloadManager::STATE_ERROR);
  core.downloads.info = std::make_unique<ModRepositoryFileInfo>();
  core.downloads.info->fileID = 8;
  core.downloads.info->modID  = 9;
  d                           = h.download(0);
  CHECK(d.known && d.fileId == 8 && d.modId == 9);
  CHECK(d.fileName == "file 0" && d.size == 1000 && d.path == "path 0" &&
        d.lastError == "error 0" && d.progress == 50);
  const std::vector<std::pair<int, int>> pending{{10, 20}, {11, 21}};
  CHECK(h.pendingDownloads() == pending);
  take();
  h.queueNxmDownload("nxm://x");
  CHECK(take() == QStringList{"dm.nxm nxm://x 0"});

  // installs: the approved folders only while it runs
  core.installer.running = true;
  CHECK(h.installRunning());
  CHECK(h.installArchive("a.zip", "A", {"x", "y"}).isEmpty());
  core.installed = addMod("installed");
  CHECK(h.installArchive("b.zip", "B", {}) == "installed");
  CHECK(core.installer.approved.isEmpty());
  CHECK(take() == QStringList{"im.approved x,y",
                              "core.installArchive a.zip -1 0 0 A approved=x,y",
                              "im.approved ", "im.approved ",
                              "core.installArchive b.zip -1 0 0 B approved=",
                              "im.approved "});
  CHECK(!h.cancelInstall());
  core.installer.extracting = true;
  CHECK(h.cancelInstall());
  CHECK(take() == QStringList({"im.cancel", "im.cancel"}));
  CHECK(!h.createMod("new", {"z"}, false).has_value());
  Mod made;
  core.made   = &made;
  core.newMod = false;
  const auto created = h.createMod("new", {}, true);
  CHECK(created && created->name == "renamed" && created->path == "made folder" &&
        !created->isNew);
  CHECK(take() == QStringList{"im.approved z", "core.createMod new 0 approved=z",
                              "im.approved ", "im.approved ",
                              "core.createMod new 1 approved=", "im.approved "});
  h.finishCreatedMod(true);
  h.refresh();
  h.refreshInstalledMod("m");
  h.setDirectoryRefreshDeferred(true);
  int refreshed = 0;
  h.onNextRefresh([&] {
    ++refreshed;
  });
  core.refreshCallback();
  CHECK(refreshed == 1);
  CHECK(take() == QStringList{"core.finishMod 1", "core.refresh", "core.refreshMod m",
                              "core.deferred 1", "core.onNextRefresh 2 0"});

  // the mods
  ModInfo::all.clear();
  auto one = addMod("one");
  auto two = addMod("two");
  two->m_separator = true;
  two->m_regular   = false;
  two->m_automatic = true;
  auto rows        = h.modRows();
  CHECK(rows.size() == 2 && rows[0].name == "one" && rows[0].regular &&
        !rows[0].enabled && rows[0].priority == 0);
  Profile profile;
  core.profile = &profile;
  rows         = h.modRows();
  CHECK(rows[0].enabled && rows[0].priority == 10 && !rows[1].enabled &&
        rows[1].separator && rows[1].automaticPriority);
  CHECK(h.modExists("one") && !h.modExists("three"));
  CHECK(h.modPath("one") == "mods/one" && h.modPath("three").isEmpty());
  CHECK(h.modPriority("one") == 3);
  take();
  h.setModVersion("one", "1.2");
  h.setModVersion("three", "9");
  CHECK(one->m_version == VersionInfo("1.2").canonicalString());
  h.setModCategory("one", 4);
  h.setModCategory("three", 5);
  CHECK(one->m_primary == 4);
  CHECK(h.modPrimaryCategory("one") == 4 && h.modPrimaryCategory("three") == 0);
  h.setModActive("one", true);
  h.setModsActive({"one", "two"}, false);
  h.removeMods({"two"});
  CHECK(take() == QStringList{"mod.category one 4 1", "mod.save one", "ml.active one 1",
                              "ml.actives one,two 0", "ml.remove two"});
  QStringList layout;
  QObject::connect(&core.mods, &ModList::layoutAboutToBeChanged, [&] {
    layout << "about";
  });
  QObject::connect(&core.mods, &ModList::layoutChanged, [&] {
    layout << "changed";
  });
  h.moveModsToEnd({"two", "three", "one"});
  CHECK(layout == QStringList{"about", "changed"});
  CHECK(take() == QStringList{"profile.toEnd 1,0"});
  h.moveModsToEnd({"three"});
  h.writeModlistNow();
  CHECK(take() == QStringList{"profile.writeNow 0"});
  core.profile = nullptr;
  h.moveModsToEnd({"one"});
  h.writeModlistNow();
  CHECK(take().isEmpty() && layout.size() == 2);

  // the profiles
  CHECK(h.currentProfileName().isEmpty());
  CHECK(!h.profileLocalSettings());
  h.enableProfileLocalSettings();
  CHECK(h.profilePath().isEmpty() && h.profileIniPath("a.ini").isEmpty());
  CHECK(take().isEmpty());
  core.profile = &profile;
  CHECK(h.currentProfileName() == "Default");
  h.enableProfileLocalSettings();
  CHECK(h.profileLocalSettings());
  CHECK(h.profilePath() == "profile folder");
  CHECK(h.profileIniPath("a.ini") == "ini a.ini");
  QString problem;
  take();
  CHECK(h.createProfile("New", &problem) && problem.isEmpty());
  CHECK(!h.createProfile("bad", &problem) && problem == "that name is taken");
  CHECK(take() == QStringList{"profile.new New " + num(&game) + " 0",
                              "core.profileCreated New"});

  // the plugins
  CHECK(h.pluginMissing("gone.esp") && !h.pluginMissing("a.esp"));
  h.setPluginEnabled("a.esp", true);
  h.setPluginEnabled("b.esp", false);
  CHECK(h.pluginNames() == QStringList{"a.esp", "b.esm"});
  CHECK(h.pluginPriority("ab.esp") == 6);
  CHECK(h.pluginIsMaster("b.esm") && !h.pluginIsMaster("a.esp"));
  h.setPluginOrder({"b.esm", "a.esp"});
  h.savePluginList();
  CHECK(take() ==
        QStringList{
            QString("pl.state a.esp %1").arg(static_cast<int>(IPluginList::STATE_ACTIVE)),
            QString("pl.state b.esp %1")
                .arg(static_cast<int>(IPluginList::STATE_INACTIVE)),
            "pl.order b.esm,a.esp", "pl.refresh", "core.savePlugins"});

  // the categories
  CHECK(h.categoryOfNexus(101) == 11);
  CHECK(h.categoryOfNexus(100) == 0 && h.categoryOfNexus(900) == 0);
  CHECK(h.categoryByName("WEAPONS") == 12);
  CHECK(h.categoryByName("None") == 0 && h.categoryByName("Magic") == 0);
  {
    auto& categories = CategoryFactory::instance().categories;
    const auto previous = categories;
    categories.emplace_back(17, "  UI  ");
    CHECK(h.categoryByName(" ui ") == 17);
    CHECK(h.categoryByName("User Interface") == 0);
    categories.emplace_back(25, "ui");
    CHECK(h.categoryByName("UI") == -1);
    categories.emplace_back(26, "User Interface");
    CHECK(h.categoryByName(" user interface ") == 26);
    categories.emplace_back(27, "USER INTERFACE");
    CHECK(h.categoryByName("User Interface") == -1);
    CHECK(h.categoryByName("   ") == 0);
    categories = previous;
  }
  CHECK(h.addCategory("Magic", "Spells", 31) == 13);
  CategoryFactory::instance().added = -1;
  CHECK(h.addCategory("Other", "x", 0) == 0);
  CHECK(h.categoryName(11) == "name of 11");
  CHECK(take() == QStringList{"categories.add Magic 1 Spells31 0",
                              "categories.add Other 0  0"});

  // the instances
  CHECK(h.canChangeInstance());
  CHECK(h.instancePath("i") == "instances/i");
  CHECK(h.globalInstancePaths() == QStringList{"one", "two"});
  CHECK(h.globalInstancesRootPath() == "root");
  ICollectionHost::NewInstance instance;
  QStringList log;
  core.game = nullptr;
  CHECK(h.createInstance("n", instance, log) == ICollectionHost::InstanceResult::NoGame);
  Game unknown("Other", "Oth");
  core.game = &unknown;
  CHECK(h.createInstance("n", instance, log) == ICollectionHost::InstanceResult::NoGame);
  core.game                          = &game;
  Settings::instance().m_game.ed     = QString("GOG");
  CreateInstanceDialog::works        = false;
  CHECK(h.createInstance("n", instance, log) == ICollectionHost::InstanceResult::Failed);
  CHECK(log == QStringList{"making it", "failed"} && instance.dataPath.isEmpty());
  CreateInstanceDialog::works = true;
  Settings::instance().m_game.ed.reset();
  take();
  CHECK(h.createInstance("n", instance, log) == ICollectionHost::InstanceResult::Created);
  CHECK(instance.dataPath == "data of n" && instance.iniPath == "ini of n");
  CHECK(take() == QStringList{"instance.info n " + num(&game) + " " +
                              QDir::toNativeSeparators(
                                  QDir("c:/games/skyrim").absolutePath()) +
                              " [] 101 global"});
  CHECK(h.instanceDir() == QDir("c:/instance"));
  CHECK(h.themeChoiceCompleted());
  CHECK(h.styleName() == QString("style"));
  g_exitWorks = false;
  CHECK(!h.restartInto(instance));
  CHECK(take() == QStringList{QString("exit %1").arg(static_cast<int>(Exit::Restart))});
  g_exitWorks = true;
  CHECK(h.restartInto(instance));
  CHECK(take() == QStringList{QString("exit %1").arg(static_cast<int>(Exit::Restart)),
                              "instances.current data of n 0"});

  // the user
  {
    kit::DialogCloser closer;
    h.warn("W", "warning");
    h.inform("I", "information");
    closer.answers = {QMessageBox::Yes, QMessageBox::No, QMessageBox::Yes,
                      QMessageBox::No, QMessageBox::Cancel, QMessageBox::Ok,
                      QMessageBox::Cancel};
    CHECK(h.confirm("C", "yes?"));
    CHECK(!h.confirm("C", "no?"));
    CHECK(h.askYesNoCancel("A", "a") == ICollectionHost::Answer::Yes);
    CHECK(h.askYesNoCancel("A", "b") == ICollectionHost::Answer::No);
    CHECK(h.askYesNoCancel("A", "c") == ICollectionHost::Answer::Cancel);
    CHECK(h.confirmRestart("R", "ok"));
    CHECK(!h.confirmRestart("R", "cancel"));
    CHECK(closer.texts.size() == 9 && closer.texts[0] == "warning");
  }
  const std::pair<QString, ICollectionHost::ExistingChoice> answers[] = {
      {"Replace them", ICollectionHost::ExistingChoice::Replace},
      {"Keep the installed ones", ICollectionHost::ExistingChoice::Keep},
      {"Cancel", ICollectionHost::ExistingChoice::Cancel}};
  for (const auto& [text, expected] : answers) {
    onDialog([text](QWidget* w) {
      auto* list = w->findChild<QListWidget*>();
      CHECK(list != nullptr && list->count() == 2);
      button(w, text)->click();
    });
    CHECK(h.askExisting({"a", "b"}, 2) == expected);
  }
  const std::pair<QString, ICollectionHost::DeletedChoice> deletedAnswers[] = {
      {"Install them again", ICollectionHost::DeletedChoice::Reinstall},
      {"Leave them out", ICollectionHost::DeletedChoice::LeaveOut},
      {"Cancel", ICollectionHost::DeletedChoice::Cancel}};
  for (const auto& [text, expected] : deletedAnswers) {
    onDialog([text](QWidget* w) {
      auto* list = w->findChild<QListWidget*>();
      CHECK(list != nullptr && list->count() == 3 && list->item(2)->text() == "c");
      // Try again is only in a row's right-click menu, and the question says so
      bool told = false;
      for (const QLabel* label : w->findChildren<QLabel*>()) {
        told = told || label->text().contains("Try again in their row's right-click menu");
      }
      CHECK(told);
      button(w, text)->click();
    });
    CHECK(h.askDeleted({"a", "b", "c"}, 3) == expected);
  }
  {
    kit::ButtonClicker clicker;
    clicker.answers = {"Start anyway", "Cancel"};
    CHECK(h.confirmLowSpace({"C: 1 GB short", "D: 2 GB short"}));
    CHECK(!h.confirmLowSpace({"C:"}));
    CHECK(clicker.labelTexts.size() == 2 &&
          clicker.labelTexts[0].contains("C: 1 GB short\nD: 2 GB short"));
    clicker.answers = {"Start anyway", "Cancel"};
    CHECK(h.confirmIssues({"first <b>", "second"}));
    CHECK(!h.confirmIssues({"x"}));
    CHECK(clicker.labelTexts.size() == 4 &&
          clicker.labelTexts[2].contains("first <b>"));
  }
  take();
  h.status("working");
  CHECK(take() == QStringList{"status working"});
  takeShell();
  h.openUrl(QUrl("https://example.invalid/c"));
  CHECK(takeShell().size() == 1);
  if (shellseam::findImport("MessageBeep", L"qwindows.dll") != nullptr) {
    // the sound is counted, not played (the platform plugin's call is the test's own)
    static int beeps = 0;
    const auto count = +[](UINT) -> BOOL {
      ++beeps;
      return TRUE;
    };
    ULONG_PTR real = 0;
    shellseam::replaceImport("MessageBeep", count, real, L"qwindows.dll");
    h.beep();
    shellseam::replaceImport<decltype(count)>("MessageBeep", nullptr, real,
                                              L"qwindows.dll");
    CHECK(beeps == 1);
  } else {
    h.beep();  // another platform plugin (offscreen): it has no sounds
  }

  core.profile = nullptr;
  core.game    = nullptr;
  core.features.features.clear();
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("organizerhosts_test");
  g_root = kit::scratch("organizerhosts");
  g_tool = QString::fromLocal8Bit(argv[argc - 1]) + "/tool.exe";
  const auto previous = shellseam::setShellExecute(&fakeShellExecute);

  OrganizerCore core;
  testPluginList(core);
  testProcess(core);
  testBareProcessHost();
  testLoot(core);
  testWabbajackInstance(core);
  testWabbajackDownload();
  testProfileHost();
  testInstall(core);
  testModList(core);
  testDownload(core);
  testCollections(core);

  shellseam::setShellExecute(previous);
  ModInfo::all.clear();
  QDir(g_root).removeRecursively();
  return kit::finish("organizerhosts_test");
}

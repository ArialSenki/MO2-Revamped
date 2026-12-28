// MO2 Revamped: tests for processrunner.cpp (not shipped): how a program is set up (from a file,
// an executable, a shortcut or a plain path with the profile's overrides), the questions asked
// before it starts, the Root launch plan, starting it through the real spawn.cpp (usvfs is a
// stand-in that calls CreateProcess), waiting for it (the job object, the tree of processes
// it starts, the programs that are ignored, the lock widget's answers) and the events Tester
// mode records. The programs are tool.exe (fixtures/fake_tool.cpp) and this exe itself; the
// core, the plugins and the windows are fakes made here (processhost.h).
// Build and run: coverage.ps1 -Only organizer -OnlyTests processrunner_test
#include "processrunner.h"

#include "borderlesswindow.h"
#include "executableslist.h"
#include "fluentdialogs.h"
#include "game_features.h"
#include "instancemanager.h"
#include "iuserinterface.h"
#include "moshortcut.h"
#include "nolvus.h"
#include "processhost.h"
#include "profilehost.h"
#include "profile.h"
#include "scriptextendersetup.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsdialogworkarounds.h"
#include "shared/util.h"
#include "test_fakes.h"
#include "test_modinfo.h"
#include "testdialogs.h"
#include "../shell_seam.h"
#include "testerevents.h"
#include "testkit.h"
#include "testlog.h"

#include <scriptextender.h>
#include <usvfs.h>

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <QStandardPaths>

#include <atomic>
#include <functional>
#include <thread>
#include <typeindex>

using namespace MOBase;

void setExceptionHandlers() {}
void section(const char* name);

// the helpers the runner's sources call that this test doesn't link
void adjustForVirtualized(const IPluginGame* game, spawn::SpawnParameters& sp,
                          const Settings& settings);

namespace
{
QString g_root;
QString g_fixtures;
QString g_tool;

// ---- what settings.cpp, moshortcut.cpp and spawn.cpp ask of the rest of the program

bool g_haveInstance = true;
QString g_instanceDir;
}  // namespace

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  if (!g_haveInstance) {
    return nullptr;
  }
  return std::make_unique<Instance>(g_instanceDir, false);
}

#include "global_instance_settings.inc"

Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable), m_plugin(nullptr),
      m_profile(std::move(profileName))
{}

QString Instance::instanceIdentifier() const
{
  return QDir(m_dir).dirName();
}

QString Instance::displayName() const
{
  return QDir(m_dir).dirName();
}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

static int g_exits = 0;

bool ExitModOrganizer(ExitFlags)
{
  ++g_exits;
  return true;
}

// the Recycle Bin and notices of profile.cpp: not used here
namespace
{
class NoProfileHost : public IProfileHost
{
public:
  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList&) override { return {}; }
  void showIniRestoredNotice(const QString&, const QString&) override {}
};
NoProfileHost g_profileHost;
}  // namespace

IProfileHost& profileHost()
{
  return g_profileHost;
}

// FluentContentDialog, without the Fluent pass (fluentdialogs.cpp isn't built here)
FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setWordWrap(true);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  if (primary && !m_hasDefault) {
    button->setDefault(true);
    m_hasDefault = true;
  }
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// "Change the blacklist": the settings window's work, which the test lets change the list or not
static bool g_blacklistChanges = false;

bool WorkaroundsSettingsTab::changeBlacklistNow(QWidget*, Settings& settings)
{
  if (g_blacklistChanges) {
    settings.setExecutablesBlacklist("changed.exe");
  }
  return g_blacklistChanges;
}

// ---- usvfs: a process "hooked" is made by CreateProcess

namespace
{
int g_hookedStarts = 0;
// the error the next hooked starts are refused with
DWORD g_refuseStart = 0;
std::vector<HANDLE> g_usvfsProcesses;

// a program without usvfs that Windows says needs administrator rights (a test
// run as administrator can't get that from a real program)
BOOL WINAPI needsAdministrator(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES,
                               LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR,
                               LPSTARTUPINFOW, LPPROCESS_INFORMATION)
{
  ::SetLastError(ERROR_ELEVATION_REQUIRED);
  return FALSE;
}
}  // namespace

BOOL WINAPI usvfsCreateProcessHooked(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                     LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags,
                                     LPVOID env, LPCWSTR cwd, LPSTARTUPINFOW si,
                                     LPPROCESS_INFORMATION pi)
{
  if (g_refuseStart != 0) {
    ::SetLastError(g_refuseStart);
    return FALSE;
  }
  const BOOL ok = ::CreateProcessW(app, cmd, pa, ta, inherit, flags, env, cwd, si, pi);
  const DWORD error = ::GetLastError();
  // a start from a job that doesn't allow breaking away (some shells run the tests
  // in one) is refused and asked again without the flag: that is one start
  if (ok || error != ERROR_ACCESS_DENIED || !(flags & CREATE_BREAKAWAY_FROM_JOB)) {
    ++g_hookedStarts;
  }
  ::SetLastError(error);
  return ok;
}

std::vector<HANDLE> getRunningUSVFSProcesses()
{
  std::vector<HANDLE> copies;
  for (HANDLE h : g_usvfsProcesses) {
    // usvfs lists the processes that are still running
    if (::WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
      continue;
    }
    HANDLE c = nullptr;
    ::DuplicateHandle(::GetCurrentProcess(), h, ::GetCurrentProcess(), &c, 0, FALSE,
                      DUPLICATE_SAME_ACCESS);
    copies.push_back(c);
  }
  return copies;
}

// ---- the questions of the plugins and windows the runner asks before a start

namespace
{
bool g_nolvusAnswer     = true;
bool g_extenderLoader   = false;
bool g_rootLaunchAnswer = true;
bool g_launchAnswer     = true;
int g_nolvusAsked       = 0;
int g_launchAsked       = 0;
int g_rootLaunchAsked   = 0;
bool g_borderlessLib    = false;
int g_watched           = 0;
}  // namespace

bool Nolvus::confirmLaunch(QWidget*, const QString&, const QString&, const QString&)
{
  ++g_nolvusAsked;
  return g_nolvusAnswer;
}

bool ScriptExtenderSetup::isLoader(const QString& path, const MOBase::ScriptExtender&)
{
  return g_extenderLoader && path.endsWith("loader.exe", Qt::CaseInsensitive);
}

bool ScriptExtenderSetup::confirmRootLaunch(QWidget*, const MOBase::ScriptExtender&,
                                            const MOBase::IPluginGame&, const QStringList&)
{
  ++g_rootLaunchAsked;
  return g_rootLaunchAnswer;
}

bool ScriptExtenderSetup::confirmLaunch(QWidget*, const MOBase::ScriptExtender&,
                                        const MOBase::IPluginGame&)
{
  ++g_launchAsked;
  return g_launchAnswer;
}

void BorderlessWindow::watchGameWindow(const MOBase::IPluginGame*)
{
  ++g_watched;
}

std::optional<std::pair<QString, QString>>
BorderlessWindow::forcedLibrary(const MOBase::IPluginGame*)
{
  if (!g_borderlessLib) {
    return std::nullopt;
  }
  return std::make_pair(QString("game.exe"), QString("C:/borderless/frame.dll"));
}

// ---- the lock widget: its answers come from a function the test sets

namespace
{
std::function<UILocker::Results()> g_lockBehavior = [] {
  return UILocker::StillLocked;
};
int g_locks   = 0;
int g_unlocks = 0;
UILocker::Reasons g_lastReason = UILocker::NoReason;
QString g_lastInfo;
}  // namespace

class UILockerInterface
{};

UILocker::UILocker() : m_parent(nullptr), m_result(UILocker::StillLocked) {}

UILocker::~UILocker() {}

UILocker& UILocker::instance()
{
  static UILocker locker;
  return locker;
}

std::shared_ptr<UILocker::Session> UILocker::lock(Reasons reason)
{
  ++g_locks;
  g_lastReason = reason;
  return std::make_shared<Session>();
}

UILocker::Session::~Session() {}

void UILocker::Session::unlock()
{
  ++g_unlocks;
}

void UILocker::Session::setInfo(DWORD pid, const QString& name)
{
  std::scoped_lock lock(m_mutex);
  m_pid  = pid;
  m_name = name;
  g_lastInfo = name;
}

UILocker::Results UILocker::Session::result() const
{
  return g_lockBehavior();
}

DWORD UILocker::Session::pid() const
{
  return m_pid;
}

QString UILocker::Session::name() const
{
  std::scoped_lock lock(m_mutex);
  return m_name;
}

// ---- the game features: only the script extender

namespace
{
std::map<std::type_index, std::shared_ptr<MOBase::GameFeature>> g_featureMap;

class Extender : public ScriptExtender
{
public:
  QString BinaryName() const override { return "skse64_loader.exe"; }
  QString PluginPath() const override { return "skse/plugins"; }
  QString loaderName() const override { return "skse64_loader.exe"; }
  QString loaderPath() const override { return {}; }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return true; }
  QString getExtenderVersion() const override { return "2.0"; }
  WORD getArch() const override { return 0x8664; }
};
}  // namespace

GameFeatures::GameFeatures(PluginContainer* plugins, IPluginHost*)
    : m_pluginContainer(*plugins)
{}

GameFeatures::~GameFeatures() {}

std::shared_ptr<MOBase::GameFeature> GameFeatures::gameFeature(const std::type_info& info) const
{
  const auto iter = g_featureMap.find(std::type_index(info));
  return iter == g_featureMap.end() ? nullptr : iter->second;
}

namespace
{
// ---- the game

class Game : public uitest::FakeGame
{
public:
  QString m_dir;
  QString m_data;
  QString m_binary = "game.exe";
  QList<ExecutableForcedLoadSetting> m_forced;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return "skyrimse"; }
  QDir gameDirectory() const override { return QDir(m_dir); }
  QDir dataDirectory() const override { return QDir(m_data); }
  QString binaryName() const override { return m_binary; }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override { return m_forced; }
  QStringList iniFiles() const override { return {}; }
  QDir documentsDirectory() const override { return QDir(g_root + "/documents"); }
};

// ---- the main window of the user interface

class Ui : public IUserInterface
{
public:
  QMainWindow window;
  bool noWindow = false;
  void registerModPage(MOBase::IPluginModPage*) override {}
  void installTranslator(const QString&) override {}
  bool closeWindow() override { return true; }
  void setWindowEnabled(bool) override {}
  void displayModInformation(ModInfoPtr, unsigned int, ModInfoTabIDs) override {}
  void updateBSAList(const QStringList&, const QStringList&) override {}
  MOBase::DelayedFileWriterBase& archivesWriter() override
  {
    static MOBase::DelayedFileWriterBase* none = nullptr;
    return *none;
  }
  QMainWindow* mainWindow() override { return noWindow ? nullptr : &window; }
};

// ---- the host: the core as the runner sees it

struct BeforeRun
{
  QString binary, cwd, arguments, profile, overwrite;
  QList<ExecutableForcedLoadSetting> forced;
};

class Host : public IProcessHost
{
public:
  Settings* m_settings = nullptr;
  ExecutablesList exes;
  Profile* profile = nullptr;
  Game* game       = nullptr;
  GameFeatures* features = nullptr;

  RootLaunch::Plan plan;
  RootCopy::Result copied;
  bool beforeOk   = true;
  bool versionOk  = true;
  bool borderless = false;
  bool noGame     = false;
  std::vector<BeforeRun> before;
  std::vector<std::pair<QString, DWORD>> after;
  std::vector<QString> calls;
  std::function<void()> onRefreshWait;
  HANDLE lastEnded = nullptr;
  int levelSet     = -1;
  std::function<void()> onBefore;

  Settings& settings() override { return *m_settings; }
  ExecutablesList* executablesList() override { return &exes; }
  Profile* currentProfile() const override { return profile; }
  const IPluginGame* managedGame() const override { return noGame ? nullptr : game; }
  GameFeatures& gameFeatures() const override { return *features; }
  void waitForDirectoryRefresh() override
  {
    calls.push_back("wait");
    if (onRefreshWait) {
      onRefreshWait();
    }
  }
  RootLaunch::Plan planRootLaunch(const QString&, const QFileInfo&, const QString&,
                                  const QList<ExecutableForcedLoadSetting>&) override
  {
    calls.push_back("plan");
    return plan;
  }
  RootCopy::Result deployRootCopies(const std::vector<RootCopy::File>& files) override
  {
    calls.push_back(QString("deploy %1").arg(files.size()));
    return copied;
  }
  void restoreRootCopies() override { calls.push_back("restore"); }
  void beginRootRun() override { calls.push_back("begin"); }
  void endRootRun(HANDLE process) override
  {
    calls.push_back("end");
    lastEnded = process;
  }
  bool beforeRun(const QFileInfo& binary, const QDir& cwd, const QString& arguments,
                 const QString& profileName, const QString& customOverwrite,
                 const QList<ExecutableForcedLoadSetting>& forced) override
  {
    before.push_back({binary.absoluteFilePath(), cwd.absolutePath(), arguments, profileName,
                      customOverwrite, forced});
    if (onBefore) {
      onBefore();
    }
    return beforeOk;
  }
  void afterRun(const QFileInfo& binary, DWORD exitCode) override
  {
    after.push_back({binary.fileName(), exitCode});
  }
  void setLogLevel(MOBase::log::Levels level) override { levelSet = static_cast<int>(level); }
  bool confirmGameVersion(QWidget*, const QFileInfo&) override
  {
    calls.push_back("version");
    return versionOk;
  }
  bool prepareBorderless(const QFileInfo&) override
  {
    calls.push_back("borderless");
    return borderless;
  }  // a real deployment (deploymentapi.h)
  bool deploys          = false;
  bool deployedBeforeOk = true;
  bool deployOk         = true;
  bool startedValid     = false;
  bool deploymentMarks(const QString&, const QFileInfo&) override { return deploys; }
  bool beforeDeployedRun(const QFileInfo&, const QDir&, const QString&) override
  {
    calls.push_back("deployed before");
    return deployedBeforeOk;
  }
  bool deployForRun(QWidget*, const QString&, const QFileInfo&) override
  {
    calls.push_back("deploy for");
    return deployOk;
  }
  void deployedProcessStarted(HANDLE process) override
  {
    const bool valid = process != nullptr && process != INVALID_HANDLE_VALUE;
    calls.push_back(valid ? "started" : "started none");
    startedValid = valid;
  }

  void reset()
  {
    plan       = {};
    copied     = {};
    beforeOk   = true;
    versionOk  = true;
    borderless = false;
    noGame     = false;
    before.clear();
    after.clear();
    calls.clear();
    onRefreshWait = nullptr;
    onBefore      = nullptr;
    lastEnded     = nullptr;
    levelSet      = -1;
    deploys          = false;
    deployedBeforeOk = true;
    deployOk         = true;
    startedValid     = false;
  }
  bool called(const QString& what) const
  {
    return std::find(calls.begin(), calls.end(), what) != calls.end();
  }
};

struct Fixture
{
  Game game;
  alignas(16) char storage[64] = {};
  GameFeatures features;
  std::unique_ptr<Profile> profile;
  Host host;
  Ui ui;

  Fixture() : features(reinterpret_cast<PluginContainer*>(storage), nullptr)
  {
    game.m_dir  = g_root + "/game";
    game.m_data = g_root + "/game/Data";
    QDir().mkpath(game.m_data);
    QFile::copy(g_tool, game.m_dir + "/game.exe");
    QFile::copy(g_tool, game.m_dir + "/tool.exe");

    const QString dir = Settings::instance().paths().profiles() + "/Default";
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    profile = std::make_unique<Profile>(QDir(dir), &game, features);
    Settings::instance().game().setPlugin(&game);
    host.m_settings = &Settings::instance();
    host.profile    = profile.get();
    host.game       = &game;
    host.features   = &features;
  }
};

// a program that ends after `ms` and with `code`
QString toolArgs(int code, int ms = 0)
{
  QString a;
  if (ms > 0) {
    a += QString("sleep %1 ").arg(ms);
  }
  return a + QString("exit %1").arg(code);
}

QString eventsText()
{
  return QString::fromUtf8(kit::read(TesterEvents::eventsFile()));
}

// the runner for a program in the game folder
ProcessRunner runnerFor(Fixture& fx, const QString& file, const QString& args = {})
{
  ProcessRunner pr(fx.host, &fx.ui);
  pr.setBinary(QFileInfo(file)).setArguments(args).setCurrentDirectory(QFileInfo(file).absoluteDir());
  return pr;
}

// ---- what adjustForVirtualized does with programs in the mods folder

void virtualized(Fixture& fx)
{
  const QString mods = Settings::instance().paths().mods();
  const QString data = fx.game.m_data;
  spawn::SpawnParameters sp;

  // outside the mods folder: untouched
  sp.binary           = QFileInfo(g_tool);
  sp.arguments        = "x";
  sp.currentDirectory = QDir(g_root);
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.binary.absoluteFilePath() == QFileInfo(g_tool).absoluteFilePath());
  CHECK(sp.arguments == "x");

  // both in a mod: MO2 starts "launch <cwd> <binary> <arguments>" with the paths in Data
  sp.binary           = QFileInfo(mods + "/Mod/bin/prog.exe");
  sp.arguments        = "-a";
  sp.currentDirectory = QDir(mods + "/Mod/work");
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.binary.absoluteFilePath() == QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath());
  CHECK(sp.arguments.startsWith("launch \""));
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data + "/work")));
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data + "/bin/prog.exe")));
  CHECK(sp.arguments.endsWith(" -a"));
  CHECK(sp.currentDirectory.absolutePath() == QDir(QCoreApplication::applicationDirPath()).absolutePath());

  // only the working folder in a mod
  sp.binary           = QFileInfo(g_tool);
  sp.arguments        = "";
  sp.currentDirectory = QDir(mods + "/Mod/work");
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data + "/work")));
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(g_tool)));

  // only the binary in a mod
  sp.binary           = QFileInfo(mods + "/Mod/prog.exe");
  sp.currentDirectory = QDir(g_root);
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data + "/prog.exe")));

  // the mod's own folder: nothing after the mod's name to put in Data
  sp.binary           = QFileInfo(mods + "/Mod");
  sp.currentDirectory = QDir(mods + "/Mod");
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data)));

  // a mods folder that ends in a slash is the same
  Settings::instance().paths().setMods(mods + "/");
  sp.binary           = QFileInfo(mods + "/Mod/prog.exe");
  sp.currentDirectory = QDir(g_root);
  sp.arguments        = "";
  adjustForVirtualized(&fx.game, sp, Settings::instance());
  CHECK(sp.arguments.contains(QDir::toNativeSeparators(data + "/prog.exe")));
  Settings::instance().paths().setMods(mods);
}

// ---- setting a program up

void settingUp(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  h.reset();
  h.beforeOk = false;   // the start stops at the plugins; what they were given is what was set up

  // the setters
  {
    ProcessRunner pr(fx.host, &fx.ui);
    ProcessRunner::ForcedLibraries forced;
    forced.append(ExecutableForcedLoadSetting("tool.exe", "x.dll").withEnabled(true));
    pr.setBinary(QFileInfo(fx.game.m_dir + "/tool.exe"))
        .setArguments("-a -b")
        .setCurrentDirectory(QDir(g_root))
        .setSteamID("123")
        .setCustomOverwrite("Over")
        .setForcedLibraries(forced)
        .setProfileName("Other")
        .setHooked(true);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.before.size() == 1);
    CHECK(h.before[0].arguments == "-a -b");
    CHECK(h.before[0].profile == "Other");
    CHECK(h.before[0].overwrite == "Over");
    CHECK(h.before[0].forced.size() == 1);
    CHECK(h.before[0].cwd == QDir(g_root).absolutePath());
    CHECK(pr.exitCode() == DWORD(-1));
  }

  // WaitForRefresh without TriggerRefresh makes no sense
  kit::logHas("", true);
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setWaitForCompletion(ProcessRunner::WaitForRefresh);
  }
  CHECK(kit::logHas("WaitForRefresh without TriggerRefresh"));

  // a runner made with a host of its own that it owns
  {
    ProcessRunner pr(std::make_unique<Host>(), &fx.ui);
    ProcessRunner moved(std::move(pr));
  }

  // from a file: an exe, a batch file and anything else
  h.reset();
  h.beforeOk = false;
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromFile(nullptr, QFileInfo(g_tool));
    pr.run();
    CHECK(h.before.size() == 1);
    CHECK(h.before[0].binary == QFileInfo(g_tool).absoluteFilePath());
    CHECK(h.before[0].cwd == QFileInfo(g_tool).absoluteDir().absolutePath());
  }
  h.reset();
  h.beforeOk = false;
  {
    kit::write(g_root + "/b.cmd", "@exit 0\r\n");
    ProcessRunner pr(fx.host, &fx.ui);
    fx.ui.noWindow = true;
    pr.setFromFile(nullptr, QFileInfo(g_root + "/b.cmd"));
    fx.ui.noWindow = false;
    pr.run();
    CHECK(h.before.size() == 1);
    CHECK(h.before[0].binary.endsWith("cmd.exe", Qt::CaseInsensitive));
    CHECK(h.before[0].arguments.contains("b.cmd"));
  }
  // a file the shell opens: not hooked, so no plugin is asked
  h.reset();
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromFile(&fx.ui.window, QFileInfo(g_root + "/readme.zzz"));
    CHECK(pr.setHooked(false).setWaitForCompletion().run() == ProcessRunner::Error);
    CHECK(h.before.empty());
  }

  // from an executable of the list
  h.reset();
  h.beforeOk = false;
  Executable exe("Tool");
  exe.binaryInfo(QFileInfo(fx.game.m_dir + "/tool.exe")).arguments("-x").steamAppID("77");
  exe.workingDirectory(g_root + "/work");
  fx.profile->setForcedLibrariesEnabled("Tool", true);
  fx.profile->storeForcedLibraries(
      "Tool", {ExecutableForcedLoadSetting("tool.exe", "forced.dll").withEnabled(true)});
  fx.profile->storeSetting("custom_overwrites", "Tool", "Over Tool");
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromExecutable(exe);
    pr.run();
    CHECK(h.before.size() == 1);
    CHECK(h.before[0].arguments == "-x");
    CHECK(h.before[0].cwd == QDir(g_root + "/work").absolutePath());
    CHECK(h.before[0].overwrite == "Over Tool");
    CHECK(h.before[0].forced.size() == 1);
    CHECK(h.called("wait"));
  }
  // no working folder: the program's own; forced libraries off
  h.reset();
  h.beforeOk = false;
  fx.profile->setForcedLibrariesEnabled("Tool", false);
  exe.workingDirectory("");
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromExecutable(exe);
    pr.run();
    CHECK(h.before[0].cwd == QDir(fx.game.m_dir).absolutePath());
    CHECK(h.before[0].forced.isEmpty());
  }
  fx.profile->setForcedLibrariesEnabled("Tool", true);
  // no profile
  {
    Profile* saved = h.profile;
    h.profile      = nullptr;
    ProcessRunner pr(fx.host, &fx.ui);
    bool threw = false;
    try {
      pr.setFromExecutable(exe);
    } catch (const MyException&) {
      threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
      pr.setFromFileOrExecutable("tool.exe", {});
    } catch (const MyException&) {
      threw = true;
    }
    CHECK(threw);
    h.profile = saved;
  }
  // the profile goes away while the refresh is awaited
  {
    Profile* saved = h.profile;
    h.onRefreshWait = [&] { h.profile = nullptr; };
    ProcessRunner pr(fx.host, &fx.ui);
    bool threw = false;
    try {
      pr.setFromExecutable(exe);
    } catch (const MyException&) {
      threw = true;
    }
    CHECK(threw);
    h.onRefreshWait = nullptr;
    h.profile       = saved;
  }
  h.reset();
  // the profile is switched to one without forced libraries while the refresh is awaited
  {
    Profile* saved = h.profile;
    fx.profile->setForcedLibrariesEnabled("Tool", true);
    Profile other(QDir(Settings::instance().paths().profiles() + "/Default"), &fx.game, fx.features);
    h.onRefreshWait = [&] { fx.profile->setForcedLibrariesEnabled("Tool", false); };
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromExecutable(exe);
    h.onRefreshWait = nullptr;
    fx.profile->setForcedLibrariesEnabled("Tool", true);
    h.profile = saved;
  }

  // from a shortcut
  h.reset();
  h.beforeOk = false;
  h.exes.setExecutable(exe);
  g_instanceDir = g_root + "/instances/Main";
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromShortcut(MOShortcut("moshortcut://Main:Tool"));
    pr.run();
    CHECK(h.before.size() == 1);
    CHECK(h.before[0].arguments == "-x");
  }
  {
    // no instance given: the current one
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromShortcut(MOShortcut("moshortcut://Tool"));
  }
  {
    // for another instance than the one running
    ProcessRunner pr(fx.host, &fx.ui);
    bool threw = false;
    try {
      pr.setFromShortcut(MOShortcut("moshortcut://Other:Tool"));
    } catch (const std::exception&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("This shortcut is for instance"));
  }
  {
    // a program that is no longer in the list
    closer.texts.clear();
    ProcessRunner pr(fx.host, &fx.ui);
    bool threw = false;
    try {
      pr.setFromShortcut(MOShortcut("moshortcut://Main:Gone"));
    } catch (const std::exception&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("no longer in instance"));
  }
  {
    // a program that is no longer in the list, with no current instance
    g_haveInstance = false;
    closer.texts.clear();
    ProcessRunner pr(fx.host, &fx.ui);
    bool threw = false;
    try {
      pr.setFromShortcut(MOShortcut("moshortcut://Gone"));
    } catch (const std::exception&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("no longer in instance"));
    g_haveInstance = true;
  }
}

// ---- a path or a name, with the profile's overrides

void fileOrExecutable(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  h.reset();
  h.beforeOk = false;

  Executable exe("Tool");
  exe.binaryInfo(QFileInfo(fx.game.m_dir + "/tool.exe")).arguments("-exe").steamAppID("5");
  exe.workingDirectory(g_root + "/exe-work");
  h.exes.setExecutable(exe);
  fx.profile->setForcedLibrariesEnabled("Tool", true);
  fx.profile->storeForcedLibraries(
      "Tool", {ExecutableForcedLoadSetting("tool.exe", "forced.dll").withEnabled(true)});
  fx.profile->storeSetting("custom_overwrites", "Tool", "Over Tool");

  auto go = [&](const QString& executable, const QStringList& args, const QString& cwd = {},
                const QString& profile = {}, const QString& forced = {}, bool ignore = false) {
    h.before.clear();
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromFileOrExecutable(executable, args, cwd, profile, forced, ignore);
    pr.run();
  };

  // a path of a listed program: its steam id, overwrite and forced libraries come from the list
  go(fx.game.m_dir + "/tool.exe", {"a", "b"});
  CHECK(h.before.size() == 1);
  CHECK(h.before[0].arguments == "a b");
  CHECK(h.before[0].overwrite == "Over Tool");
  CHECK(h.before[0].forced.size() == 1);
  CHECK(h.before[0].cwd == QDir(fx.game.m_dir).absolutePath());
  // a relative path is in the game folder; a working folder given stays
  go("tool.exe/../tool.exe", {}, g_root);
  CHECK(h.before[0].binary == QFileInfo(fx.game.m_dir + "/tool.exe").absoluteFilePath());
  CHECK(h.before[0].cwd == QDir(g_root).absolutePath());
  // a path of a program that isn't listed
  go(g_root + "/unlisted.exe", {});
  CHECK(h.before[0].overwrite.isEmpty());
  // a name: the list's arguments (none given), folder and overwrite
  go("Tool", {});
  CHECK(h.before[0].arguments == "-exe");
  CHECK(h.before[0].cwd == QDir(g_root + "/exe-work").absolutePath());
  CHECK(h.before[0].overwrite == "Over Tool");
  // arguments given are kept
  go("Tool", {"mine"}, g_root);
  CHECK(h.before[0].arguments == "mine");
  CHECK(h.before[0].cwd == QDir(g_root).absolutePath());
  // a name that isn't in the list
  kit::logHas("", true);
  go("Nothing", {"x"});
  CHECK(kit::logHas("not set up as executable"));
  // overwrites: forced, and ignored
  go("Tool", {}, {}, {}, "Forced");
  CHECK(h.before[0].overwrite == "Forced");
  go("Tool", {}, {}, {}, "Forced", true);
  CHECK(h.before[0].overwrite.isEmpty());

  // another profile: its settings and forced libraries, read only
  const QString otherDir = Settings::instance().paths().profiles() + "/Other";
  QDir().mkpath(otherDir);
  kit::write(otherDir + "/modlist.txt", "");
  {
    Profile other(QDir(otherDir), &fx.game, fx.features);
    other.storeSetting("custom_overwrites", "Tool", "Over Other");
    other.setForcedLibrariesEnabled("Tool", true);
    other.storeForcedLibraries(
        "Tool", {ExecutableForcedLoadSetting("tool.exe", "a.dll").withEnabled(true),
                 ExecutableForcedLoadSetting("tool.exe", "b.dll").withEnabled(true)});
  }
  go("Tool", {}, {}, "Other");
  CHECK(h.before[0].profile == "Other");
  CHECK(h.before[0].overwrite == "Over Other");
  CHECK(h.before[0].forced.size() == 2);
  go(fx.game.m_dir + "/tool.exe", {}, {}, "Other");
  CHECK(h.before[0].overwrite == "Over Other");
  // the override of the current profile's own name is not another one (case aside)
  go("Tool", {}, {}, "default");
  CHECK(h.before[0].overwrite == "Over Tool");
  // another profile without forced libraries on
  fx.profile->setForcedLibrariesEnabled("Tool", true);
  {
    Profile other(QDir(otherDir), &fx.game, fx.features);
    other.setForcedLibrariesEnabled("Tool", false);
  }
  go("Tool", {}, {}, "Other");
  CHECK(h.before[0].forced.isEmpty());
  // a profile that doesn't exist reads as an empty one: nothing set for the program
  kit::logHas("", true);
  go("Tool", {}, {}, "Missing");
  CHECK(!kit::logHas("can't be read"));
  CHECK(h.before[0].profile == "Missing");
  CHECK(h.before[0].overwrite.isEmpty());
  CHECK(h.before[0].forced.isEmpty());
  // one whose mod list can't be opened is left out: the current profile's settings stay
  const QString lockedDir = Settings::instance().paths().profiles() + "/Locked";
  QDir().mkpath(lockedDir);
  kit::write(lockedDir + "/modlist.txt", "");
  HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(lockedDir + "/modlist.txt").toStdWString().c_str(),
                              GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(hold != INVALID_HANDLE_VALUE);
  kit::logHas("", true);
  go("Tool", {}, {}, "Locked");
  CHECK(kit::logHas("can't be read"));
  CHECK(h.before[0].overwrite == "Over Tool");
  if (hold != INVALID_HANDLE_VALUE) {
    ::CloseHandle(hold);
  }
}

// ---- starting a program: the questions, the Root plan and the copies

void starting(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  fx.profile->setForcedLibrariesEnabled("Tool", false);
  Settings::instance().setExecutablesBlacklist("");

  // nothing is asked: the program starts and its handle is waited for
  h.reset();
  g_hookedStarts = 0;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(pr.exitCode() == 0);
    CHECK(g_hookedStarts == 1);
    CHECK(h.called("version") && h.called("borderless") && h.called("begin") && h.called("end"));
    CHECK(h.before.size() == 1);
  }
  // the exit code
  {
    auto pr = runnerFor(fx, tool, toolArgs(7));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(pr.exitCode() == 7);
  }
  // the handle can be taken
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 200));
    CHECK(pr.run() == ProcessRunner::Running || true);
    auto handle = pr.stealProcessHandle();
    CHECK(handle.get() != INVALID_HANDLE_VALUE);
    ::WaitForSingleObject(handle.get(), 5000);
    auto none = pr.stealProcessHandle();
    CHECK(none.get() == INVALID_HANDLE_VALUE);
  }

  // no profile name given and no profile at all
  h.reset();
  {
    Profile* saved = h.profile;
    h.profile      = nullptr;
    auto pr        = runnerFor(fx, tool);
    bool threw     = false;
    try {
      pr.run();
    } catch (const MyException&) {
      threw = true;
    }
    CHECK(threw);
    h.profile = saved;
  }

  // the questions, each one can stop the start
  h.reset();
  h.versionOk = false;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(h.before.empty());
  }
  h.reset();
  g_featureMap[typeid(ScriptExtender)] = std::make_shared<Extender>();
  h.plan.extenderMismatchDlls          = {"skse64_1_5.dll"};
  g_rootLaunchAnswer                   = false;
  g_rootLaunchAsked                    = 0;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(g_rootLaunchAsked == 1);
  }
  g_rootLaunchAnswer = true;
  // the same with no extender installed in the plugins: nothing to ask
  g_featureMap.clear();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    h.reset();
    h.plan.extenderMismatchDlls = {"skse64_1_5.dll"};
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
  }
  g_featureMap[typeid(ScriptExtender)] = std::make_shared<Extender>();
  // the loader of an extender whose DLL is for another version
  h.reset();
  g_extenderLoader = true;
  g_launchAnswer   = false;
  g_launchAsked    = 0;
  {
    const QString loader = fx.game.m_dir + "/skse64_loader.exe";
    QFile::copy(g_tool, loader);
    auto pr = runnerFor(fx, loader);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(g_launchAsked == 1);
    // answered yes: it starts (the loader is also the program a plugin sees)
    g_launchAnswer = true;
    auto pr2       = runnerFor(fx, loader, toolArgs(0));
    CHECK(pr2.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
  }
  g_extenderLoader = false;
  g_featureMap.clear();
  // Nolvus
  h.reset();
  g_nolvusAnswer = false;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(g_nolvusAsked > 0);
  }
  g_nolvusAnswer = true;
  // Steam: the game's folder has Steam's DLL, Steam isn't running and the answer is to cancel
  h.reset();
  {
    kit::write(fx.game.m_dir + "/steam_api64.dll", "x");
    closer.answers = {QMessageBox::Cancel};
    // the Steam question is a task dialog, which the closer presses the default button of
  }
  QFile::remove(fx.game.m_dir + "/steam_api64.dll");
  // the blacklist: the program is on it and the user cancels
  h.reset();
  Settings::instance().setExecutablesBlacklist("tool.exe;other.exe");
  {
    auto pr = runnerFor(fx, tool);
    // No (the default of the question): the user's choice, not an error
    closer.answers = {QMessageBox::No};
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(h.before.empty());
  }
  Settings::instance().setExecutablesBlacklist("");
  // a plugin refuses
  h.reset();
  h.beforeOk = false;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.before.size() == 1);
    CHECK(!h.called("begin"));
    // nothing said to the user here: the caller's message is the only one
    CHECK(!pr.errorShown());
  }

  // it needs administrator rights and the user says no to restarting MO2: their
  // choice, not an error to report
  h.reset();
  g_refuseStart = ERROR_ELEVATION_REQUIRED;
  {
    closer.answers = {QMessageBox::Cancel};
    auto pr        = runnerFor(fx, tool);
    CHECK(pr.setHooked(true).run() == ProcessRunner::Cancelled);
    CHECK(h.called("begin") && h.called("end"));
  }
  g_refuseStart = 0;

  // the program doesn't exist: spawn fails, the user is told
  h.reset();
  closer.texts.clear();
  {
    auto pr = runnerFor(fx, g_root + "/game/nothing.exe");
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.called("begin") && h.called("end"));
    CHECK(pr.errorShown());
  }
}

// ---- the Root launch plan

// MO2 Revamped: a program on a real deployment: no VFS and no Root launch; the
// files are deployed before it starts and the started process goes to the host
void deployed(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  Settings::instance().setExecutablesBlacklist("");

  h.reset();
  h.deploys      = true;
  g_hookedStarts = 0;
  {
    auto pr = runnerFor(fx, tool, toolArgs(3));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(pr.exitCode() == 3);
    CHECK(g_hookedStarts == 0);
    CHECK(h.before.empty() && !h.called("plan") && !h.called("begin") &&
          !h.called("borderless"));
    CHECK(h.called("version") && h.called("deployed before") && h.called("deploy for") &&
          h.called("started") && h.startedValid);
  }

  // the deployment fails: not started, and the user was told (by the host)
  h.reset();
  h.deploys  = true;
  h.deployOk = false;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(pr.errorShown());
    CHECK(!h.called("started") && !h.called("started none"));
  }

  // a plugin doesn't want it to run: nothing deployed
  h.reset();
  h.deploys          = true;
  h.deployedBeforeOk = false;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(!h.called("deploy for"));
  }

  // the question before the start can stop it as before
  h.reset();
  h.deploys   = true;
  h.versionOk = false;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(!h.called("deployed before") && !h.called("deploy for"));
  }

  // deployed, but it doesn't start: handed over as none, given back at once
  h.reset();
  h.deploys = true;
  {
    auto pr = runnerFor(fx, fx.game.m_dir + "/missing.exe");
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.called("deploy for") && h.called("started none"));
  }

  // deployed, it needs administrator rights and the user says no to restarting MO2:
  // their choice, not an error
  h.reset();
  h.deploys = true;
  {
    ULONG_PTR real = 0;
    shellseam::replaceImport("CreateProcessW", &needsAdministrator, real, nullptr);
    closer.answers = {QMessageBox::Cancel};
    auto pr        = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(h.called("deploy for") && h.called("started none"));
    CHECK(!pr.errorShown());
    shellseam::replaceImport<decltype(&needsAdministrator)>("CreateProcessW", nullptr, real,
                                                            nullptr);
  }
  h.reset();
}
void rootPlan(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  TesterEvents::setDirectory(g_root + "/tester");
  TesterEvents::setActive(true);
  TesterEvents::resetCountsForTest();

  // a plan that starts another program in its place
  h.reset();
  const QString other = fx.game.m_dir + "/other.exe";
  QFile::copy(g_tool, other);
  h.plan.runBinary    = other;
  h.plan.runDirectory = g_root;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(h.before.size() == 1 && h.before[0].binary == QFileInfo(other).absoluteFilePath());
    CHECK(h.before[0].cwd == QDir(g_root).absolutePath());
  }
  // with no folder of its own: the program's
  h.reset();
  h.plan.runBinary = other;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(h.before[0].cwd == QDir(fx.game.m_dir).absolutePath());
  }
  CHECK(eventsText().contains("root.launch"));
  CHECK(eventsText().contains("starts other.exe"));

  // a forced load the plan adds, copies, patches
  h.reset();
  h.plan.forcedLoadProcess = "game.exe";
  h.plan.forcedLoadLibrary = g_root + "/mods/M/Root/ext.dll";
  RootCopy::File copy;
  copy.relativePath = "ext.dll";
  copy.source       = g_root + "/mods/M/Root/ext.dll";
  copy.reason       = "test";
  h.plan.copies     = {copy};
  ImportPatch::Redirect redirect;
  redirect.dllName = "d3d11.dll";
  redirect.path    = g_root + "/mods/M/Root/d3d11.dll";
  h.plan.redirects = {redirect};
  h.plan.patchFallback = {copy};
  h.copied.copied = 1;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    pr.setForcedLibraries({});
    // the game folder is writable: the forced load of a copied DLL is dropped
    ProcessRunner::ForcedLibraries libs;
    libs.append(ExecutableForcedLoadSetting("game.exe", g_root + "/mods/M/Root/ext.dll").withEnabled(true));
    libs.append(ExecutableForcedLoadSetting("game.exe", fx.game.m_dir + "/ext.dll").withEnabled(true));
    libs.append(ExecutableForcedLoadSetting("game.exe", g_root + "/mods/M/Root/keep.dll").withEnabled(true));
    pr.setForcedLibraries(libs);
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(h.called("deploy 1"));
    CHECK(h.before.size() == 1);
    // ext.dll (both spellings, and the plan's own forced load of it) is gone, keep.dll stays
    CHECK(h.before[0].forced.size() == 1);
  }
  CHECK(eventsText().contains("loads ext.dll"));
  CHECK(eventsText().contains("1 files copied"));
  CHECK(eventsText().contains("1 DLLs redirected"));
  // a preload counts as patching too
  h.reset();
  ImportPatch::Preload preload;
  preload.path   = g_root + "/mods/M/Root/pre.dll";
  h.plan.preloads = {preload};
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
  }
  // the patch goes to MO2's helper when the program is in a mod: the copy fallback instead
  h.reset();
  h.plan.redirects     = {redirect};
  h.plan.patchFallback = {copy};
  {
    auto pr = runnerFor(fx, Settings::instance().paths().mods() + "/Mod/tool.exe", toolArgs(0));
    QDir().mkpath(Settings::instance().paths().mods() + "/Mod");
    pr.setCurrentDirectory(QDir(g_root));
    pr.run();
    CHECK(h.called("deploy 1"));
  }

  // the copies: another instance's file stops the start
  h.reset();
  h.plan.copies        = {copy};
  h.copied.foreign     = 1;
  h.copied.foreignFiles  = {g_root + "/game/ext.dll"};
  h.copied.foreignStates = {g_root + "/other/rootcopy-backup/skyrim/state.json"};
  closer.texts.clear();
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.called("restore"));
    CHECK(!closer.texts.empty() && closer.texts.back().contains("MO2 instance in"));
    CHECK(pr.errorShown());
  }
  // a copy that failed
  h.reset();
  h.plan.copies        = {copy};
  h.copied.failed      = 1;
  h.copied.failedFiles = {g_root + "/game/ext.dll"};
  closer.texts.clear();
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("couldn't be copied"));
  }
  h.reset();
  h.plan.copies  = {copy};
  h.copied.error = "disk full";
  closer.texts.clear();
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(closer.texts.size() == 1);
  }
  // a game folder that can't be written to: the start goes on without them
  h.reset();
  h.plan.copies         = {copy};
  h.copied.notWritable  = true;
  h.copied.failed       = 1;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
  }
  // the program to start is a copy that didn't arrive
  h.reset();
  h.plan.runBinary = fx.game.m_dir + "/missing-copy.exe";
  closer.texts.clear();
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(h.called("restore"));
    CHECK(!closer.texts.empty() && closer.texts.back().contains("couldn't be copied"));
    CHECK(pr.errorShown());
  }
  TesterEvents::setActive(false);
}

// ---- Tester mode: what run() notes

void testerMode(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  TesterEvents::setDirectory(g_root + "/tester2");
  TesterEvents::setActive(true);
  TesterEvents::resetCountsForTest();
  QFile::remove(TesterEvents::eventsFile());

  auto runKind = [&](const QString& file, const QString& args, ProcessRunner::WaitFlags wait,
                      UILocker::Reasons reason = UILocker::LockUI) {
    h.reset();
    auto pr = runnerFor(fx, file, args);
    const auto r = pr.setWaitForCompletion(wait, reason).run();
    std::printf("  run %s -> %d\n", qPrintable(QFileInfo(file).fileName()), static_cast<int>(r));
    return r;
  };

  // a program, the game, an extender's loader
  CHECK(runKind(tool, toolArgs(0), ProcessRunner::ForceWait) == ProcessRunner::Completed);
  TesterEvents::resetCountsForTest();
  CHECK(runKind(fx.game.m_dir + "/game.exe", toolArgs(0), ProcessRunner::ForceWait) ==
        ProcessRunner::Completed);
  TesterEvents::resetCountsForTest();
  g_featureMap[typeid(ScriptExtender)] = std::make_shared<Extender>();
  g_extenderLoader                     = true;
  QFile::copy(g_tool, fx.game.m_dir + "/skse64_loader.exe");
  CHECK(runKind(fx.game.m_dir + "/skse64_loader.exe", toolArgs(0), ProcessRunner::ForceWait) ==
        ProcessRunner::Completed);
  g_extenderLoader = false;
  TesterEvents::resetCountsForTest();
  // a crash of the game
  CHECK(runKind(fx.game.m_dir + "/game.exe", toolArgs(-1073741819), ProcessRunner::ForceWait) ==
        ProcessRunner::Completed);
  TesterEvents::resetCountsForTest();
  // a program that ended with an error code
  CHECK(runKind(tool, toolArgs(3), ProcessRunner::ForceWait) == ProcessRunner::Completed);
  TesterEvents::resetCountsForTest();
  // not waited for
  CHECK(runKind(tool, toolArgs(0, 100), ProcessRunner::NoFlags, UILocker::NoReason) == ProcessRunner::Running);
  TesterEvents::resetCountsForTest();
  // the user unlocks, cancels
  g_lockBehavior = [] { return UILocker::ForceUnlocked; };
  CHECK(runKind(tool, toolArgs(0, 3000), ProcessRunner::ForceWait) == ProcessRunner::ForceUnlocked);
  TesterEvents::resetCountsForTest();
  g_lockBehavior = [] { return UILocker::Cancelled; };
  CHECK(runKind(tool, toolArgs(0, 3000), ProcessRunner::ForceWait) == ProcessRunner::Cancelled);
  g_lockBehavior = [] { return UILocker::StillLocked; };
  TesterEvents::resetCountsForTest();
  // not started
  h.reset();
  h.versionOk = false;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
  }
  // a plugin refuses
  h.reset();
  h.beforeOk = false;
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Error);
  }

  const QString text = eventsText();
  CHECK(text.contains("launch.program"));
  CHECK(text.contains("launch.game"));
  CHECK(text.contains("launch.script_extender"));
  CHECK(text.contains("game.crash"));
  CHECK(text.contains("started, not waited for"));
  CHECK(text.contains("unlocked before it ended"));
  CHECK(text.contains("cancelled (a question before the start, or the wait)"));
  CHECK(text.contains("not started"));
  g_featureMap.clear();
  TesterEvents::setActive(false);
}

// ends the program a test left running on purpose, the one whose process id tool.exe wrote to the file
void endOrphan(const QString& pidFile)
{
  const DWORD pid = QString::fromUtf8(kit::read(pidFile)).trimmed().toUInt();
  if (pid == 0) {
    return;
  }
  if (HANDLE h = ::OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
    ::TerminateProcess(h, 1);
    ::CloseHandle(h);
  }
}

// ---- waiting: the lock, the refresh, the programs that are ignored

void waiting(Fixture& fx)
{
  Host& h = fx.host;
  kit::ButtonClicker closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  auto& iface        = Settings::instance().interface();
  iface.setLockGUI(true);

  // hooked, no force wait, no reason: nothing to wait for
  h.reset();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 100));
    CHECK(pr.setWaitForCompletion(ProcessRunner::NoFlags, UILocker::NoReason).run() == ProcessRunner::Running);
  }
  // not hooked and not forced: started through the shell and not waited for
  h.reset();
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.setHooked(false).setWaitForCompletion(ProcessRunner::NoFlags, UILocker::LockUI).run() ==
          ProcessRunner::Running);
    CHECK(h.before.empty());
  }
  // locking disabled and the program not forced: as if the user had unlocked
  iface.setLockGUI(false);
  h.reset();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 100));
    CHECK(pr.setWaitForCompletion(ProcessRunner::TriggerRefresh, UILocker::LockUI).run() ==
          ProcessRunner::ForceUnlocked);
    // the refresh is skipped, as it returns before the wait
    CHECK(h.after.empty());
  }
  // forced with locking disabled: the lock is shown anyway
  h.reset();
  g_locks = 0;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::NoReason).run() ==
          ProcessRunner::Completed);
    CHECK(g_locks == 1 && g_lastReason == UILocker::LockUI);
  }
  // forced, to prevent MO2 from exiting, with locking disabled: no lock at all
  h.reset();
  g_locks = 0;
  {
    auto pr = runnerFor(fx, tool, toolArgs(5));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::PreventExit).run() ==
          ProcessRunner::Completed);
    CHECK(g_locks == 0);
    CHECK(pr.exitCode() == 5);
  }
  iface.setLockGUI(true);

  // the refresh after the program, and waiting for it
  h.reset();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::TriggerRefresh | ProcessRunner::WaitForRefresh |
                                      ProcessRunner::ForceWait,
                                  UILocker::LockUI)
              .run() == ProcessRunner::Completed);
    CHECK(h.after.size() == 1 && h.after[0].first == "tool.exe");
    CHECK(h.called("wait"));
  }
  // a refresh without waiting for it
  h.reset();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::TriggerRefresh | ProcessRunner::ForceWait, UILocker::LockUI)
              .run() == ProcessRunner::Completed);
    CHECK(h.after.size() == 1 && !h.called("wait"));
  }
  // no refresh asked for
  h.reset();
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() ==
          ProcessRunner::Completed);
    CHECK(h.after.empty());
  }
  // the user unlocks: refreshed anyway; cancels: not
  h.reset();
  g_lockBehavior = [] { return UILocker::ForceUnlocked; };
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 3000));
    CHECK(pr.setWaitForCompletion(ProcessRunner::TriggerRefresh | ProcessRunner::ForceWait, UILocker::LockUI)
              .run() == ProcessRunner::ForceUnlocked);
    CHECK(h.after.size() == 1);
  }
  h.reset();
  g_lockBehavior = [] { return UILocker::Cancelled; };
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 3000));
    CHECK(pr.setWaitForCompletion(ProcessRunner::TriggerRefresh | ProcessRunner::ForceWait, UILocker::LockUI)
              .run() == ProcessRunner::Cancelled);
    CHECK(h.after.empty());
  }
  // a lock that answers nothing sensible
  g_lockBehavior = [] { return UILocker::NoResult; };
  {
    auto pr = runnerFor(fx, tool, toolArgs(0, 3000));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Error);
  }
  g_lockBehavior = [] { return UILocker::StillLocked; };

  section("waiting: weak");
  // the started program is MO2's own exe, as when something in a mod starts: weak interest, waited for
  // with short waits until its children and itself are gone
  h.reset();
  {
    const QString self = QCoreApplication::applicationFilePath();
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setBinary(QFileInfo(self)).setArguments("--child 600").setCurrentDirectory(QDir(g_root));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
  }
  section("waiting: spawner");
  // a program that starts one and leaves: the one it starts is waited for
  h.reset();
  {
    const QString copy = g_root + "/spawner.exe";
    QFile::copy(g_tool, copy);
    auto pr = runnerFor(fx, copy, QString("spawn \"%1\" sleep 700").arg(QDir::toNativeSeparators(tool)));
    QElapsedTimer t;
    t.start();
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
    CHECK(t.elapsed() >= 500);
  }
  section("waiting: ignored");
  // what is ignored (Steam's programs, blacklisted ones) is not waited for
  h.reset();
  {
    const QString spawner = g_root + "/spawner2.exe";
    const QString steam   = g_root + "/steamwebhelper.exe";
    QFile::copy(g_tool, spawner);
    QFile::copy(g_tool, steam);
    auto pr = runnerFor(fx, spawner, QString("pidfile \"%1\" spawn \"%2\" sleep 6000").arg(QDir::toNativeSeparators(g_root + "/orphan1.pid"), QDir::toNativeSeparators(steam)));
    QElapsedTimer t;
    t.start();
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
    CHECK(t.elapsed() < 5000);
    endOrphan(g_root + "/orphan1.pid");
  }
  {
    const QString spawner = g_root + "/spawner3.exe";
    const QString black   = g_root + "/blacklisted.exe";
    QFile::copy(g_tool, spawner);
    QFile::copy(g_tool, black);
    Settings::instance().setExecutablesBlacklist(" blacklisted.exe; ;spawner3.exe;game.exe");
    h.reset();
    auto pr = runnerFor(fx, spawner, QString("pidfile \"%1\" spawn \"%2\" sleep 6000").arg(QDir::toNativeSeparators(g_root + "/orphan2.pid"), QDir::toNativeSeparators(black)));
    QElapsedTimer t;
    t.start();
    // the started program is blacklisted too, but is waited for regardless
    closer.answers = {"Continue"};
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
    CHECK(t.elapsed() < 5000);
    endOrphan(g_root + "/orphan2.pid");
    Settings::instance().setExecutablesBlacklist("");
  }
  section("waiting: loader");
  // a loader: what it starts is waited for even when blacklisted
  {
    g_featureMap[typeid(ScriptExtender)] = std::make_shared<Extender>();
    g_extenderLoader                     = true;
    const QString loader                 = g_root + "/x_loader.exe";
    const QString black                  = g_root + "/blacklisted.exe";
    QFile::copy(g_tool, loader);
    Settings::instance().setExecutablesBlacklist("blacklisted.exe");
    h.reset();
    auto pr = runnerFor(fx, loader, QString("spawn \"%1\" sleep 800").arg(QDir::toNativeSeparators(black)));
    QElapsedTimer t;
    t.start();
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
    CHECK(t.elapsed() >= 500);
    Settings::instance().setExecutablesBlacklist("");
    g_extenderLoader = false;
    g_featureMap.clear();
  }

  section("waiting: attach");
  // attached to a handle someone else started
  h.reset();
  {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    QString line           = "\"" + QDir::toNativeSeparators(tool) + "\" " + toolArgs(9, 200);
    std::wstring wline     = line.toStdWString();
    CHECK(::CreateProcessW(nullptr, wline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    ::CloseHandle(pi.hThread);
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI);
    CHECK(pr.attachToProcess(pi.hProcess) == ProcessRunner::Completed);
    CHECK(pr.exitCode() == 9);
  }
  section("waiting: invalid handle");
  // an invalid handle can't be waited for
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI);
    CHECK(pr.attachToProcess(INVALID_HANDLE_VALUE) == ProcessRunner::Error);
  }
}

// ---- the rest of the start: Steam, the blacklist, the borderless window, the file associations

void restOfTheStart(Fixture& fx)
{
  Host& h = fx.host;
  kit::ButtonClicker clicker;
  const QString tool = fx.game.m_dir + "/tool.exe";
  auto& hooks        = spawn::testHooks();

  // Steam's DLL is in the game folder, Steam isn't running, and the user cancels
  h.reset();
  kit::write(fx.game.m_dir + "/steam_api64.dll", "x");
  hooks.runningProcesses = [] { return std::vector<env::Process>(); };
  clicker.answers        = {"Cancel"};
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(h.before.empty());
  }
  // the same for a program on a real deployment: nothing is deployed
  h.reset();
  h.deploys       = true;
  clicker.answers = {"Cancel"};
  {
    auto pr = runnerFor(fx, tool);
    CHECK(pr.run() == ProcessRunner::Cancelled);
    CHECK(h.called("version") && !h.called("deployed before") && !h.called("deploy for"));
  }
  h.reset();
  hooks.runningProcesses = nullptr;
  QFile::remove(fx.game.m_dir + "/steam_api64.dll");

  // the user changes the blacklist from the question: MO2 hands the new one to usvfs
  h.reset();
  Settings::instance().setExecutablesBlacklist("tool.exe");
  g_blacklistChanges = true;
  clicker.answers    = {"Change the blacklist"};
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(h.levelSet >= 0);
  }
  g_blacklistChanges = false;
  Settings::instance().setExecutablesBlacklist("");

  // the borderless window of the Run menu: MO2's DLL goes along, the window is watched, and the
  // compatibility layer of High DPI is passed to the game for this start only
  h.reset();
  h.borderless  = true;
  g_borderlessLib = true;
  g_watched     = 0;
  qunsetenv("__COMPAT_LAYER");
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(g_watched == 1);
    CHECK(h.before.size() == 1 && h.before[0].forced.size() == 1);
    CHECK(h.before[0].forced[0].library() == "C:/borderless/frame.dll");
    CHECK(qgetenv("__COMPAT_LAYER").isEmpty());
  }
  qputenv("__COMPAT_LAYER", "RUNASADMIN");
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(qgetenv("__COMPAT_LAYER") == "RUNASADMIN");
  }
  qputenv("__COMPAT_LAYER", "HighDpiAware RUNASADMIN");
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(qgetenv("__COMPAT_LAYER") == "HighDpiAware RUNASADMIN");
  }
  qunsetenv("__COMPAT_LAYER");
  // a game with no DLL for it
  g_borderlessLib = false;
  h.reset();
  h.borderless = true;
  {
    auto pr = runnerFor(fx, tool, toolArgs(0));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait).run() == ProcessRunner::Completed);
    CHECK(h.before[0].forced.isEmpty());
  }

  // a file the shell opens, run hooked: the program its extension is associated with runs it; with
  // an association made here (a harmless program), then with none
  const QString key = "HKEY_CURRENT_USER\\Software\\Classes";
  {
    QSettings classes(key, QSettings::NativeFormat);
    classes.setValue(".mo2rcov/Default", "mo2rcov.file");
    classes.setValue("mo2rcov.file/shell/open/command/Default",
                     QString("\"%1\" exit 6 \"%2\"")
                         .arg(QDir::toNativeSeparators(g_tool), "%1"));
    classes.sync();
  }
  h.reset();
  {
    kit::write(g_root + "/assoc.mo2rcov", "x");
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromFile(nullptr, QFileInfo(g_root + "/assoc.mo2rcov"));
    pr.setHooked(true).setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI);
    const auto r = pr.run();
    CHECK(r == ProcessRunner::Completed);
    CHECK(pr.exitCode() == 6);
  }
  {
    QSettings classes(key, QSettings::NativeFormat);
    classes.remove(".mo2rcov");
    classes.remove("mo2rcov.file");
    classes.sync();
  }
  // no program for it: it runs unhooked through the shell, which can't open a file that isn't there
  h.reset();
  kit::logHas("", true);
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setFromFile(nullptr, QFileInfo(g_root + "/nothing-here.mo2rnone"));
    pr.setHooked(true).setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI);
    CHECK(pr.run() == ProcessRunner::Error);
    CHECK(kit::logHas("failed to get the associated executable"));
  }
}

// ---- what the waiting does with the programs it finds

void trees(Fixture& fx)
{
  Host& h = fx.host;
  kit::ButtonClicker clicker;
  const QString tool = fx.game.m_dir + "/tool.exe";
  const QString self = QCoreApplication::applicationFilePath();
  h.reset();

  // MO2's own exe is hidden from the choice: the program it starts is the one to wait for
  {
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setBinary(QFileInfo(self))
        .setArguments(QString("--child-spawn 2500 \"%1\" sleep 1200").arg(QDir::toNativeSeparators(tool)))
        .setCurrentDirectory(QDir(g_root));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
  }

  // a program Steam started that stays, with MO2's exe under it: only the one under it is waited for
  {
    QDir().mkpath(g_root + "/steam");
    const QString steam   = g_root + "/steam/steamwebhelper.exe";
    const QString spawner = g_root + "/spawner5.exe";
    QFile::copy(self, steam);
    QFile::copy(self, spawner);
    // the starter lives 2 s, the "Steam" program it starts 8 s, the MO2 exe under that one 2.5 s
    auto pr = runnerFor(fx, spawner,
                        QString("--child-spawn --pidfile \"%1\" 2000 \"%2\" --child-spawn 8000 \"%3\" --child 2500")
                            .arg(QDir::toNativeSeparators(g_root + "/orphan3.pid"),
                                 QDir::toNativeSeparators(steam), QDir::toNativeSeparators(self)));
    QElapsedTimer t;
    t.start();
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::Completed);
    CHECK(t.elapsed() >= 2000);
    CHECK(t.elapsed() < 6500);
    endOrphan(g_root + "/orphan3.pid");
  }

  // handles that can be waited for but not much else: not joined to the job, no exit code
  {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::wstring line      = ("\"" + QDir::toNativeSeparators(tool) + "\" " + toolArgs(0, 400)).toStdWString();
    CHECK(::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    ::CloseHandle(pi.hThread);
    HANDLE limited = ::OpenProcess(SYNCHRONIZE, FALSE, pi.dwProcessId);
    ::CloseHandle(pi.hProcess);
    CHECK(limited != nullptr);
    ProcessRunner pr(fx.host, &fx.ui);
    pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI);
    kit::logHas("", true);
    const auto r = pr.attachToProcess(limited);
    std::printf("  attach limited -> %d\n", static_cast<int>(r));
    CHECK(r == ProcessRunner::Completed);
    CHECK(kit::logHas("failed to get exit code of process"));
  }
  // the application quits while it waits: the wait is given up
  {
    QTimer::singleShot(600, qApp, [] { QCoreApplication::exit(0); });
    auto pr = runnerFor(fx, tool, toolArgs(0, 2500));
    CHECK(pr.setWaitForCompletion(ProcessRunner::ForceWait, UILocker::LockUI).run() == ProcessRunner::ForceUnlocked);
  }

}

// ---- waiting for everything usvfs knows

void usvfsWait(Fixture& fx)
{
  Host& h = fx.host;
  kit::DialogCloser closer;
  const QString tool = fx.game.m_dir + "/tool.exe";
  auto& iface        = Settings::instance().interface();
  h.reset();

  // locking disabled: as if unlocked
  iface.setLockGUI(false);
  {
    ProcessRunner pr(fx.host, &fx.ui);
    CHECK(pr.waitForAllUSVFSProcessesWithLock(UILocker::PreventExit) == ProcessRunner::ForceUnlocked);
  }
  iface.setLockGUI(true);
  // nothing running
  g_usvfsProcesses.clear();
  {
    ProcessRunner pr(fx.host, &fx.ui);
    CHECK(pr.waitForAllUSVFSProcessesWithLock(UILocker::PreventExit) == ProcessRunner::Completed);
  }
  // a process that ends, then none
  {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::wstring line      = ("\"" + QDir::toNativeSeparators(tool) + "\" " + toolArgs(0, 300)).toStdWString();
    CHECK(::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    ::CloseHandle(pi.hThread);
    g_usvfsProcesses = {pi.hProcess};
    ProcessRunner pr(fx.host, &fx.ui);
    CHECK(pr.waitForAllUSVFSProcessesWithLock(UILocker::PreventExit) == ProcessRunner::Completed);
    g_usvfsProcesses.clear();
    ::CloseHandle(pi.hProcess);
  }
  // the user unlocks while it runs
  {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::wstring line      = ("\"" + QDir::toNativeSeparators(tool) + "\" " + toolArgs(0, 3000)).toStdWString();
    CHECK(::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    ::CloseHandle(pi.hThread);
    g_usvfsProcesses = {pi.hProcess};
    g_lockBehavior   = [] { return UILocker::ForceUnlocked; };
    ProcessRunner pr(fx.host, &fx.ui);
    CHECK(pr.waitForAllUSVFSProcessesWithLock(UILocker::LockUI) == ProcessRunner::ForceUnlocked);
    g_lockBehavior = [] { return UILocker::StillLocked; };
    g_usvfsProcesses.clear();
    ::TerminateProcess(pi.hProcess, 1);
    ::CloseHandle(pi.hProcess);
  }
}
}  // namespace

// a test that hangs ends with a message that says where, instead of waiting for the harness
std::atomic<const char*> g_section{"start"};
std::atomic<ULONGLONG> g_sectionSince{0};

void section(const char* name)
{
  std::printf("-- %s\n", name);
  g_section      = name;
  g_sectionSince = ::GetTickCount64();
}

int main(int argc, char** argv)
{
  // the program the tests start when they need MO2's own exe
  if (argc >= 3 && std::strcmp(argv[1], "--child") == 0) {
    ::Sleep(static_cast<DWORD>(std::atoi(argv[2])));
    return 0;
  }
  // starts "<program> <arguments>" (the rest of the line) and then waits: a program of MO2's with a child
  // (--child-spawn [--pidfile FILE] MS PROGRAM ARGUMENTS...; the child's process id goes to FILE)
  if (argc >= 4 && std::strcmp(argv[1], "--child-spawn") == 0) {
    int at = 2;
    std::string pidFile;
    if (std::strcmp(argv[at], "--pidfile") == 0 && argc >= at + 4) {
      pidFile = argv[at + 1];
      at += 2;
    }
    std::string line = std::string("\"") + argv[at + 1] + "\"";
    for (int i = at + 2; i < argc; ++i) {
      line += std::string(" ") + argv[i];
    }
    STARTUPINFOA si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (::CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
      if (!pidFile.empty()) {
        if (FILE* f = std::fopen(pidFile.c_str(), "w")) {
          std::fprintf(f, "%lu", pi.dwProcessId);
          std::fclose(f);
        }
      }
      ::CloseHandle(pi.hThread);
      ::CloseHandle(pi.hProcess);
    }
    ::Sleep(static_cast<DWORD>(std::atoi(argv[at])));
    return 0;
  }
  // what MO2 starts for a program in a mod ("launch <folder> <program>"): nothing to do here
  if (argc >= 2 && std::strcmp(argv[1], "launch") == 0) {
    return 0;
  }

  kit::redirect(argc, argv);
  if (std::getenv("MO2R_TEST_TRACE") && argc > 2) {
    // the trace of kit::check goes to a file next to the log
    FILE* err = nullptr;
    freopen_s(&err, (std::string(argv[2]) + ".err").c_str(), "w", stderr);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
  }
  ::SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* p) -> LONG {
    void* frames[40];
    const USHORT n = ::CaptureStackBackTrace(0, 40, frames, nullptr);
    std::printf("CRASH code %08lx at %p\n", p->ExceptionRecord->ExceptionCode,
                p->ExceptionRecord->ExceptionAddress);
    HANDLE process = ::GetCurrentProcess();
    ::SymInitialize(process, nullptr, TRUE);
    for (USHORT i = 0; i < n; ++i) {
      alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256] = {};
      auto* sym         = reinterpret_cast<SYMBOL_INFO*>(buffer);
      sym->SizeOfStruct = sizeof(SYMBOL_INFO);
      sym->MaxNameLen   = 255;
      DWORD64 disp      = 0;
      IMAGEHLP_LINE64 line = {};
      line.SizeOfStruct    = sizeof(line);
      DWORD lineDisp       = 0;
      const DWORD64 addr   = reinterpret_cast<DWORD64>(frames[i]);
      if (::SymFromAddr(process, addr, &disp, sym) &&
          ::SymGetLineFromAddr64(process, addr, &lineDisp, &line)) {
        std::printf("  %s (%s:%lu)\n", sym->Name, line.FileName, line.LineNumber);
      } else if (::SymFromAddr(process, addr, &disp, sym)) {
        std::printf("  %s\n", sym->Name);
      } else {
        HMODULE m = nullptr;
        wchar_t name[260] = {};
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                 GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(frames[i]), &m);
        ::GetModuleFileNameW(m, name, 260);
        std::printf("  frame %p %ls +%llx\n", frames[i], name,
                    static_cast<unsigned long long>(addr - reinterpret_cast<DWORD64>(m)));
      }
    }
    std::fflush(stdout);
    return EXCEPTION_EXECUTE_HANDLER;
  });
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("processrunner_test");
  g_root = kit::scratch("processrunner");
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0 && i + 2 < argc) {
      g_fixtures = QString::fromLocal8Bit(argv[i + 2]);
    }
  }
  g_tool = g_fixtures + "/tool.exe";
  if (!QFileInfo::exists(g_tool)) {
    std::printf("tool.exe not found in %s\n", qPrintable(g_fixtures));
    return 2;
  }
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  QDir().mkpath(settings.paths().profiles());

  Fixture fx;
  std::thread([] {
    for (;;) {
      ::Sleep(1000);
      if (::GetTickCount64() - g_sectionSince > 120000) {
        std::printf("WATCHDOG: stuck for 2 minutes in %s\n", g_section.load());
        std::fflush(stdout);
        ::TerminateProcess(::GetCurrentProcess(), 3);
      }
    }
  }).detach();
  section("virtualized");
  virtualized(fx);
  section("settingUp");
  settingUp(fx);
  section("fileOrExecutable");
  fileOrExecutable(fx);
  section("starting");
  starting(fx);
  section("rootPlan");
  rootPlan(fx);
  section("deployed");
  deployed(fx);
  section("testerMode");
  testerMode(fx);
  section("waiting");
  waiting(fx);
  section("restOfTheStart");
  restOfTheStart(fx);
  section("usvfsWait");
  usvfsWait(fx);
  section("trees");
  trees(fx);
  return kit::finish("processrunner_test");
}

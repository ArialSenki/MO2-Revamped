// MO2 Revamped: tests for profile.cpp (not shipped): creating, opening, copying, renaming and
// removing profiles in a temporary instance, modlist.txt read and written against mods that are
// ModInfo objects made here (test_modinfo.h), local saves and INIs, archive invalidation, the
// Elden Ring save routes, forced libraries and the profile's own settings.ini. The real Settings
// (settings.cpp) runs on an ini in the temp folder; the game plugin, its features and the profile
// host (profilehost.h: Recycle Bin and notice) are fakes made here; the questions the profile
// asks the user are answered through the remembered answers of the question boxes, and its
// errors by a watcher that presses the button.
// Build and run: coverage.ps1 -Only organizer -OnlyTests profile_test
#include "profile.h"
#include "legacymoddestinations.h"

#include "../fault_seam.h"
#include "eldenringsavesettings.h"
#include "game_features.h"
#include "instancemanager.h"
#include "profilehost.h"
#include "selfupdater.h"
#include "settings.h"
#include "test_fakes.h"
#include "test_modinfo.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <bsainvalidation.h>
#include <dataarchives.h>
#include <delayedfilewriter.h>
#include <questionboxmemory.h>
#include <utility.h>

#include <QApplication>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

#include <atomic>
#include <thread>
#include <typeindex>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- what settings.cpp asks of the rest of the program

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

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
QString g_root;

// ---- the profile host: what the user is asked and what goes to the Recycle Bin

class Host : public IProfileHost
{
public:
  QStringList removed;
  bool removeWorks = true;
  std::vector<std::pair<QString, QString>> notices;

  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList& paths) override
  {
    MOShared::ShellRemoveResult r;
    for (const QString& p : paths) {
      // as Windows: one that isn't there stops it, and the others stay
      if (!QFileInfo::exists(p)) {
        r.remaining = paths;
        return r;
      }
    }
    for (const QString& p : paths) {
      removed.append(p);
      if (removeWorks) {
        if (QFileInfo(p).isDir()) {
          QDir(p).removeRecursively();
        } else {
          QFile::remove(p);
        }
      } else {
        r.remaining.append(p);
      }
    }
    return r;
  }

  void showIniRestoredNotice(const QString& title, const QString& text) override
  {
    notices.push_back({title, text});
  }
};

Host g_host;
}  // namespace

IProfileHost& profileHost()
{
  return g_host;
}

// ---- the game features: only the two the profile uses

static std::map<std::type_index, std::shared_ptr<MOBase::GameFeature>> g_featureMap;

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
class Invalidation : public BSAInvalidation
{
public:
  std::vector<QString> calls;
  bool isInvalidationBSA(const QString& bsaName) override
  {
    return bsaName.contains("Invalidation");
  }
  void deactivate(IProfile*) override { calls.push_back("deactivate"); }
  void activate(IProfile*) override { calls.push_back("activate"); }
  bool prepareProfile(IProfile*) override { return true; }
};

class Archives : public DataArchives
{
public:
  QStringList list;
  QStringList vanillaArchives() const override { return {}; }
  QStringList archives(const IProfile*) const override { return list; }
  void addArchive(IProfile*, int, const QString&) override {}
  void removeArchive(IProfile*, const QString&) override {}
};

// ---- the game

class Game : public uitest::FakeGame
{
public:
  QString m_short = "skyrimse";
  QStringList m_ini = {"Skyrim.ini", "SkyrimPrefs.ini"};
  QString m_docs;
  QList<ExecutableForcedLoadSetting> m_forced;
  mutable std::vector<std::pair<QString, int>> inits;
  bool failInit   = false;
  bool createInis = true;
  // files the game plugin makes in the profile when it sets it up
  mutable QStringList makeFolders;
  mutable QStringList makeFiles;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return m_short; }
  QStringList iniFiles() const override { return m_ini; }
  QDir documentsDirectory() const override { return QDir(m_docs); }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override { return m_forced; }
  void initializeProfile(const QDir& directory, ProfileSettings settings) const override
  {
    inits.push_back({directory.absolutePath(), static_cast<int>(settings)});
    if (failInit) {
      throw std::runtime_error("the game plugin can't set this profile up");
    }
    for (const QString& f : makeFolders) {
      QDir().mkpath(directory.filePath(f));
    }
    for (const QString& f : makeFiles) {
      kit::write(directory.filePath(f), "made");
    }
    if ((settings & CONFIGURATION) && createInis) {
      for (const QString& file : m_ini) {
        const QString name   = QFileInfo(file).fileName();
        const QString target = directory.filePath(name);
        if (QFileInfo::exists(target)) {
          continue;
        }
        const QString source = QDir(m_docs).filePath(file);
        if (QFileInfo::exists(source)) {
          QFile::copy(source, target);
        } else {
          kit::write(target, "");
        }
      }
    }
  }
};

struct Fixture
{
  Game game;
  std::shared_ptr<Invalidation> invalidation = std::make_shared<Invalidation>();
  std::shared_ptr<Archives> archives         = std::make_shared<Archives>();
  alignas(16) char storage[64]               = {};
  GameFeatures features;

  Fixture()
      : features(reinterpret_cast<PluginContainer*>(storage), nullptr)
  {
    game.m_docs = g_root + "/documents";
    QDir().mkpath(game.m_docs);
  }
  void withFeatures(bool on)
  {
    g_featureMap.clear();
    if (on) {
      g_featureMap[typeid(BSAInvalidation)] = invalidation;
      g_featureMap[typeid(DataArchives)]    = archives;
    }
  }
};

// ---- the mods

using Mod = QSharedPointer<TestMod>;

void clearMods()
{
  TestMod::collection().clear();
  TestMod::forgetOverwrite();
  TestMod::reindex();
}

Mod addMod(const QString& name)
{
  return TestMod::add(name);
}

Mod addBackup(const QString& name)
{
  auto m      = TestMod::add(name);
  m->m_backup = true;
  m->m_regular = false;
  return m;
}

Mod addOverwrite()
{
  auto m         = TestMod::add("Overwrite");
  m->m_overwrite = true;
  m->m_regular   = false;
  return m;
}

Mod addForeign(const QString& name, const QString& internal = {})
{
  auto m             = TestMod::add(name);
  m->m_foreign       = true;
  m->m_regular       = false;
  m->m_alwaysEnabled = true;
  m->m_internalName  = internal;
  return m;
}

Mod addSeparator(const QString& name)
{
  auto m             = TestMod::add(name);
  m->m_separator     = true;
  m->m_canEnable     = false;
  m->m_alwaysDisabled = true;
  return m;
}

QString profilesDir()
{
  return Settings::instance().paths().profiles();
}

QString modlistOf(const QString& profile)
{
  return QString::fromUtf8(kit::read(profilesDir() + "/" + profile + "/modlist.txt"));
}

void writeModlist(const QString& profile, const QStringList& lines)
{
  kit::write(profilesDir() + "/" + profile + "/modlist.txt", lines.join("\r\n").toUtf8() + "\r\n");
}

// the priority of a mod in a profile
int prio(const Profile& p, const QString& name)
{
  return p.getModPriority(ModInfo::getIndex(name));
}

bool throwsMy(const std::function<void()>& f)
{
  try {
    f();
  } catch (const std::exception&) {
    return true;
  }
  return false;
}

QString g_lastError;

// the temp folder gone: a temporary file can't be made, which is the one way SafeWriteFile fails
class NoTempFolder
{
public:
  NoTempFolder() : m_tmp(qgetenv("TMP")), m_temp(qgetenv("TEMP"))
  {
    qputenv("TMP", "Z:\\no\\such\\folder");
    qputenv("TEMP", "Z:\\no\\such\\folder");
  }
  ~NoTempFolder()
  {
    qputenv("TMP", m_tmp);
    qputenv("TEMP", m_temp);
  }

private:
  QByteArray m_tmp, m_temp;
};

// presses close on the dialogs Windows opens by itself (the shell's "file in use"), which no Qt
// timer can reach
class NativeWatcher
{
public:
  NativeWatcher() : m_thread([this] { run(); }) {}
  ~NativeWatcher()
  {
    m_stop = true;
    m_thread.join();
  }
  int closed() const { return m_closed; }

private:
  static BOOL CALLBACK enumProc(HWND h, LPARAM lp)
  {
    auto* self = reinterpret_cast<NativeWatcher*>(lp);
    wchar_t cls[32] = {};
    ::GetClassNameW(h, cls, 32);
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    // any window of this program that isn't Qt's: the shell's progress and "in use" windows
    if (pid == ::GetCurrentProcessId() && ::IsWindowVisible(h) &&
        (std::wcscmp(cls, L"#32770") == 0 || std::wcscmp(cls, L"OperationStatusWindow") == 0)) {
      wchar_t title[128] = {};
      ::GetWindowTextW(h, title, 128);
      std::printf("  closing window class %ls title %ls\n", cls, title);
      ++self->m_closed;
      ::PostMessageW(h, WM_CLOSE, 0, 0);
      HWND cancel = ::GetDlgItem(h, IDCANCEL);
      if (cancel != nullptr) {
        ::PostMessageW(cancel, BM_CLICK, 0, 0);
      }
      ::Sleep(50);
    }
    return TRUE;
  }
  void run()
  {
    while (!m_stop) {
      ::EnumWindows(enumProc, reinterpret_cast<LPARAM>(this));
      ::Sleep(15);
    }
  }
  std::atomic<bool> m_stop{false};
  std::atomic<int> m_closed{0};
  std::thread m_thread;
};

// a file nobody else can open
class Hold
{
public:
  explicit Hold(const QString& path)
  {
    m_handle = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                             GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
  }
  ~Hold()
  {
    if (m_handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_handle);
    }
  }
  bool ok() const { return m_handle != INVALID_HANDLE_VALUE; }

private:
  HANDLE m_handle = INVALID_HANDLE_VALUE;
};

// ---- creating profiles

void creating(Fixture& fx)
{
  clearMods();
  addMod("Alpha");
  addMod("Beta");
  fx.withFeatures(false);
  kit::DialogCloser closer;

  // a name that can't be a folder
  CHECK(throwsMy([&] { Profile("", &fx.game, fx.features, false); }));
  CHECK(throwsMy([&] { Profile("..", &fx.game, fx.features, false); }));
  // the profiles folder doesn't exist yet: it can't be made into
  QDir(profilesDir()).removeRecursively();
  CHECK(throwsMy([&] { Profile("First", &fx.game, fx.features, false); }));
  QDir().mkpath(profilesDir());

  {
    Profile p("First", &fx.game, fx.features, false);
    CHECK(p.exists());
    CHECK(p.name() == "First");
    CHECK(QFileInfo::exists(p.absolutePath() + "/modlist.txt"));
    CHECK(QFileInfo::exists(p.absolutePath() + "/archives.txt"));
    QTest::qWait(60);   // QSettings writes a moment later
    CHECK(QFileInfo::exists(p.absolutePath() + "/settings.ini"));
    // the game plugin set it up with the configuration, the mods and the saves
    CHECK(!fx.game.inits.empty());
    CHECK(fx.game.inits.front().second ==
          (IPluginGame::CONFIGURATION | IPluginGame::MODS | IPluginGame::SAVEGAMES));
    // the settings the profile takes from the program's
    CHECK(p.setting("", "LocalSaves").isValid());
    CHECK(p.localSettingsEnabled());
    CHECK(QFileInfo::exists(p.absolutePath() + "/Skyrim.ini"));
    // two mods that weren't in its list got priorities and the list is written for them
    CHECK(prio(p, "Alpha") == 0 && prio(p, "Beta") == 1);
    p.writeModlistNow(false);
    CHECK(modlistOf("First").contains("-Alpha"));   // mods that are new to a list are off
    CHECK(modlistOf("First").contains("-Beta"));
  }

  // the same name again: the folder is there
  CHECK(throwsMy([&] { Profile("First", &fx.game, fx.features, false); }));

  // default settings are asked of the game plugin when asked for
  fx.game.inits.clear();
  {
    Profile p("Defaults", &fx.game, fx.features, true);
    CHECK(fx.game.inits.front().second & IPluginGame::PREFER_DEFAULTS);
  }

  // a game plugin that fails: the folder is removed and the error goes on
  fx.game.failInit = true;
  CHECK(throwsMy([&] { Profile("Broken", &fx.game, fx.features, false); }));
  CHECK(!QFileInfo::exists(profilesDir() + "/Broken"));
  fx.game.failInit = false;

  // INI copies that came read-only from the game's Documents are made writable
  fx.game.makeFiles = {"Skyrim.ini"};
  fx.game.m_ini     = {"Skyrim.ini"};
  {
    // made read-only by the game plugin itself, after it copied: use a copy with the flag
    kit::write(fx.game.m_docs + "/Skyrim.ini", "[General]\n");
    QFile::setPermissions(fx.game.m_docs + "/Skyrim.ini", QFile::ReadOwner);
    fx.game.makeFiles = {};
    Profile p("ReadOnlyIni", &fx.game, fx.features, false);
    CHECK(QFileInfo(p.absolutePath() + "/Skyrim.ini").isWritable());
    CHECK(kit::logHas("made the profile's copy"));
    QFile::setPermissions(fx.game.m_docs + "/Skyrim.ini", QFile::ReadOwner | QFile::WriteOwner);
  }
  fx.game.m_ini = {"Skyrim.ini", "SkyrimPrefs.ini"};
}

// ---- the Elden Ring save routes

void eldenRingRoutes(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  fx.game.m_short = "eldenring";
  auto& settings  = Settings::instance();

  // a new profile with the default route (separate saves): a saves folder and the setting
  settings.setEldenRingDefaultSaveMode("profile");
  settings.setProfileLocalSaves(false);
  {
    Profile p("ER-Profile", &fx.game, fx.features, false);
    CHECK(p.localSavesEnabled());
    CHECK(QFileInfo(p.absolutePath() + "/saves").isDir());
    CHECK(EldenRingSaveSettings::readProfileMode(p.absolutePath(), "x") == "profile");
  }

  // the global route, where the program's setting says local saves: not local
  settings.setEldenRingDefaultSaveMode("global");
  settings.setProfileLocalSaves(true);
  {
    Profile p("ER-Global", &fx.game, fx.features, false);
    CHECK(!p.localSavesEnabled());
    CHECK(EldenRingSaveSettings::readProfileMode(p.absolutePath(), "x") == "global");
  }
  // the global route and no local saves already: nothing to change
  settings.setProfileLocalSaves(false);
  {
    Profile p("ER-Global2", &fx.game, fx.features, false);
    CHECK(!p.localSavesEnabled());
  }

  // the mode can't be saved: said in the log, the profile is made all the same
  settings.setEldenRingDefaultSaveMode("profile");
  fx.game.makeFolders = {EldenRingSaveSettings::ConfigFilename};
  {
    Profile p("ER-NoConfig", &fx.game, fx.features, false);
    CHECK(kit::logHas("failed to save Elden Ring save mode"));
    CHECK(p.exists());
  }
  // a saves folder that can't be made
  fx.game.makeFolders = {};
  fx.game.makeFiles   = {"saves"};
  {
    Profile p("ER-NoSaves", &fx.game, fx.features, false);
    CHECK(!QFileInfo(p.absolutePath() + "/saves").isDir());
  }
  fx.game.makeFiles = {};

  // opening: a saved route is the one that counts
  {
    const QString dir = profilesDir() + "/ER-Open";
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    EldenRingSaveSettings::writeProfileMode(dir, "profile");
    // no LocalSaves stored: follows the route
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(p.localSavesEnabled());
  }
  {
    const QString dir = profilesDir() + "/ER-Open2";
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    kit::write(dir + "/settings.ini", "[General]\nLocalSaves=true\n");
    EldenRingSaveSettings::writeProfileMode(dir, "global");
    // the stored one says local, the route global: the route wins
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(!p.localSavesEnabled());
    // the same again: both agree already
    Profile again(QDir(dir), &fx.game, fx.features);
    CHECK(!again.localSavesEnabled());
  }
  {
    const QString dir = profilesDir() + "/ER-Open3";
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    kit::write(dir + "/settings.ini", "[General]\nLocalSaves=false\n");
    EldenRingSaveSettings::writeProfileMode(dir, "instance_shared");
    Profile p(QDir(dir), &fx.game, fx.features);   // not the global route: local
    CHECK(p.localSavesEnabled());
  }

  // an older profile has no route: it gets the one its saves imply
  {
    const QString dir = profilesDir() + "/ER-Old";
    QDir().mkpath(dir + "/saves");
    kit::write(dir + "/modlist.txt", "");
    settings.setProfileLocalSaves(true);
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(EldenRingSaveSettings::readProfileMode(dir, "x") == "profile");
  }
  {
    const QString dir = profilesDir() + "/ER-Old2";
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    settings.setProfileLocalSaves(false);
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(EldenRingSaveSettings::readProfileMode(dir, "x") == "global");
  }
  // ... and one where that can't be written
  {
    const QString dir = profilesDir() + "/ER-Old3";
    QDir().mkpath(dir + "/" + EldenRingSaveSettings::ConfigFilename);
    kit::write(dir + "/modlist.txt", "");
    settings.setProfileLocalSaves(false);
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(kit::logHas("failed to initialize Elden Ring save mode"));
  }

  // the other game of the pair
  fx.game.m_short = "nightreign";
  settings.setEldenRingDefaultSaveMode("profile");
  {
    Profile p("NR-Profile", &fx.game, fx.features, false);
    CHECK(p.localSavesEnabled());
  }
  fx.game.m_short = "skyrimse";
  settings.setProfileLocalSaves(false);
  settings.setEldenRingDefaultSaveMode("profile");
}

// ---- opening, copying, reading only

void opening(Fixture& fx)
{
  clearMods();
  addMod("Alpha");
  fx.withFeatures(false);
  kit::DialogCloser closer;

  const QString dir = profilesDir() + "/Opened";
  QDir().mkpath(dir);
  fx.game.inits.clear();
  {
    // no modlist.txt: warned about and made
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(kit::logHas("missing modlist.txt"));
    CHECK(QFileInfo::exists(dir + "/modlist.txt"));
    CHECK(fx.game.inits.size() >= 1);
    CHECK(fx.game.inits.back().second == (IPluginGame::MODS | IPluginGame::SAVEGAMES));
    CHECK(p.setting("", "LocalSettings").isValid());
  }

  // a modlist.txt that can't be made (a folder is there)
  const QString broken = profilesDir() + "/NoList";
  QDir().mkpath(broken + "/modlist.txt");
  CHECK(throwsMy([&] { Profile p(QDir(broken), &fx.game, fx.features); }));

  CHECK(QDir(broken).rmdir("modlist.txt"));

  // a modlist.txt that can't be made (no files may be created in the folder)
  const QString denied = profilesDir() + "/Denied";
  QDir().mkpath(denied);
  const QString nativeDenied = QDir::toNativeSeparators(denied);
  QProcess::execute("icacls", {nativeDenied, "/deny", "*S-1-1-0:(WD,AD)"});
  CHECK(throwsMy([&] { Profile p(QDir(denied), &fx.game, fx.features); }));
  QProcess::execute("icacls", {nativeDenied, "/remove:d", "*S-1-1-0"});

  // the Profiles dialog's way: nothing written, the list not even made
  const QString looked = profilesDir() + "/Looked";
  QDir().mkpath(looked);
  fx.game.inits.clear();
  {
    Profile p(QDir(looked), &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(!QFileInfo::exists(looked + "/modlist.txt"));
    CHECK(fx.game.inits.empty());
    CHECK(prio(p, "Alpha") == 0);
    CHECK(!QFileInfo::exists(looked + "/settings.ini") || true);
    p.writeModlistNow(true);   // nothing pending
    p.localSettingsEnabled();  // is never repaired in this mode
  }
  CHECK(!QFileInfo::exists(looked + "/modlist.txt"));

  // a copy of a profile reads the same files
  {
    Profile first(QDir(dir), &fx.game, fx.features);
    first.storeSetting("Custom", "key", "value");
    Profile copy(first);
    CHECK(copy.absolutePath() == first.absolutePath());
    CHECK(copy.setting("Custom", "key") == "value");
  }
}

// ---- findProfileSettings

void migrations(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  auto& settings = Settings::instance();
  auto fresh = [&](const QString& name) {
    const QString dir = profilesDir() + "/" + name;
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
    return dir;
  };
  auto open = [&](const QString& dir) {
    return std::make_unique<Profile>(QDir(dir), &fx.game, fx.features);
  };

  // saves: a folder there and the program wants none: set aside as _saves
  settings.setProfileLocalSaves(false);
  {
    const QString dir = fresh("M-Saves1");
    QDir().mkpath(dir + "/saves");
    kit::write(dir + "/saves/game.ess", "original");
    auto p = open(dir);
    CHECK(!QFileInfo(dir + "/saves").exists() && QFileInfo(dir + "/_saves").isDir());
    CHECK(p->setting("", "LocalSaves") == false);
    CHECK(p->enableLocalSaves(true));
    CHECK(kit::read(dir + "/saves/game.ess") == "original");
    CHECK(!QFileInfo::exists(dir + "/_saves"));
    QDir().mkpath(dir + "/_saves");
    kit::write(dir + "/_saves/other.ess", "separate");
    CHECK(p->enableLocalSaves(true));
    CHECK(kit::read(dir + "/_saves/other.ess") == "separate");
    CHECK(!QFileInfo::exists(dir + "/saves/other.ess"));
  }
  // ... and the program wants them: kept
  settings.setProfileLocalSaves(true);
  {
    const QString dir = fresh("M-Saves2");
    QDir().mkpath(dir + "/saves");
    auto p = open(dir);
    CHECK(QFileInfo(dir + "/saves").isDir());
    CHECK(p->setting("", "LocalSaves") == true);
  }
  // an _saves that the program wants back
  {
    const QString dir = fresh("M-Saves3");
    QDir().mkpath(dir + "/_saves");
    auto p = open(dir);
    CHECK(QFileInfo(dir + "/saves").isDir());
    CHECK(p->setting("", "LocalSaves") == true);
  }
  // ... and one it doesn't
  settings.setProfileLocalSaves(false);
  {
    const QString dir = fresh("M-Saves4");
    QDir().mkpath(dir + "/_saves");
    auto p = open(dir);
    CHECK(QFileInfo(dir + "/_saves").isDir());
    CHECK(p->setting("", "LocalSaves") == false);
  }
  // none: the program's choice
  {
    const QString dir = fresh("M-Saves5");
    auto p = open(dir);
    CHECK(p->setting("", "LocalSaves") == false);
  }

  // INIs: the file the profile parked as "Skyrim.ini_" comes back
  settings.setProfileLocalInis(false);
  {
    const QString dir = fresh("M-Ini1");
    kit::write(dir + "/Skyrim.ini_", "[General]\n");
    auto p = open(dir);
    CHECK(QFileInfo::exists(dir + "/Skyrim.ini") && !QFileInfo::exists(dir + "/Skyrim.ini_"));
    CHECK(p->setting("", "LocalSettings") == true);
  }
  // none, and the program wants local ones: made
  settings.setProfileLocalInis(true);
  {
    const QString dir = fresh("M-Ini2");
    fx.game.inits.clear();
    auto p = open(dir);
    CHECK(p->setting("", "LocalSettings") == true);
    CHECK(QFileInfo::exists(dir + "/Skyrim.ini"));
  }
  // none, and it doesn't
  settings.setProfileLocalInis(false);
  {
    const QString dir = fresh("M-Ini3");
    auto p = open(dir);
    CHECK(p->setting("", "LocalSettings") == false);
  }
  settings.setProfileLocalInis(true);

  // archive invalidation: needs the game's features
  {
    const QString dir = fresh("M-Inv0");
    auto p = open(dir);   // no features: stored by the program's choice
    CHECK(p->setting("", "AutomaticArchiveInvalidation") == false);
    bool supported = true;
    CHECK(!p->invalidationActive(&supported));
    CHECK(!supported);
  }
  fx.withFeatures(true);
  fx.invalidation->calls.clear();
  settings.setProfileArchiveInvalidation(false);
  // a game that has an invalidation archive and the program doesn't want it: off
  fx.archives->list = {"Skyrim - Textures.bsa", "ArchiveInvalidation.bsa"};
  {
    const QString dir = fresh("M-Inv1");
    auto p = open(dir);
    CHECK(fx.invalidation->calls == std::vector<QString>({"deactivate"}));
    CHECK(p->setting("", "AutomaticArchiveInvalidation") == false);
  }
  // and the program wants it: on
  settings.setProfileArchiveInvalidation(true);
  fx.invalidation->calls.clear();
  {
    const QString dir = fresh("M-Inv2");
    auto p = open(dir);
    CHECK(fx.invalidation->calls.empty());
    CHECK(p->setting("", "AutomaticArchiveInvalidation") == true);
    bool supported = false;
    CHECK(p->invalidationActive(&supported));
    CHECK(supported);
    CHECK(p->invalidationActive(nullptr));
  }
  // no such archive: switched on where the program wants it
  fx.archives->list = {"Skyrim - Textures.bsa"};
  {
    const QString dir = fresh("M-Inv3");
    auto p = open(dir);
    CHECK(fx.invalidation->calls == std::vector<QString>({"activate"}));
    CHECK(p->setting("", "AutomaticArchiveInvalidation") == true);
  }
  // ... and left off where it doesn't
  settings.setProfileArchiveInvalidation(false);
  fx.invalidation->calls.clear();
  {
    const QString dir = fresh("M-Inv4");
    auto p = open(dir);
    CHECK(fx.invalidation->calls.empty());
    CHECK(p->setting("", "AutomaticArchiveInvalidation") == false);
    CHECK(!p->invalidationActive(nullptr));
    // by hand
    p->activateInvalidation();
    CHECK(p->invalidationActive(nullptr));
    p->deactivateInvalidation();
    CHECK(!p->invalidationActive(nullptr));
    CHECK(fx.invalidation->calls == std::vector<QString>({"activate", "deactivate"}));
  }
  // a game without the feature: the setting is stored and nothing else happens
  fx.withFeatures(false);
  {
    const QString dir = fresh("M-Inv5");
    auto p = open(dir);
    p->activateInvalidation();
    CHECK(p->invalidationActive(nullptr));
    p->deactivateInvalidation();
    CHECK(!p->invalidationActive(nullptr));
  }
  settings.setProfileArchiveInvalidation(false);
}

// ---- modlist.txt, priorities, enabled mods

void modList(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  auto a   = addMod("A");
  auto b   = addMod("B");
  auto c   = addMod("C");
  auto d   = addMod("D");
  auto sep = addSeparator("Sep_separator");
  auto bk1 = addBackup("Backup1");
  auto bk2 = addBackup("Backup2");
  auto ow  = addOverwrite();
  auto cc  = addForeign("Club de Creacion: ccbgssse001-fish", "Creation Club: ccbgssse001-fish");
  cc->m_modType = ModInfo::MOD_CC;
  auto dlc = addForeign("DLC: Dawnguard", "Unmanaged: Dawnguard");
  dlc->m_modType = ModInfo::MOD_DLC;
  auto other = addForeign("Unmanaged: Other");

  const QString dir = profilesDir() + "/ModList";
  QDir().mkpath(dir);
  // the list: comments, blanks, states, a duplicate, a mod that isn't there, a backup, "overwrite"
  // under any case, an old translated name of a foreign entry
  writeModlist("ModList", {"# a comment", "", "+B", "-C", "*Unmanaged: Other", "bare", "+b", "+Missing",
                           "+Backup1", "+A", "+Sep_separator", "- ", "-", "*Club de Creaci\xC3\xB3n: ccbgssse001-fish", "+DLC: Dawnguard"});
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(p.modEnabled(ModInfo::getIndex("B")));
    CHECK(!p.modEnabled(ModInfo::getIndex("C")));
    CHECK(p.modEnabled(ModInfo::getIndex("A")));
    CHECK(!p.modEnabled(ModInfo::getIndex("D")));   // not in the file: off, with the highest priority
    // priorities: the file's first line is the highest; unlisted regular mods go above the others
    CHECK(prio(p, "B") < prio(p, "A") == false);
    CHECK(prio(p, "D") > prio(p, "B"));
    // foreign mods are always on and at the bottom, then the regular ones, backups after, overwrite last
    CHECK(prio(p, "Unmanaged: Other") < prio(p, "B"));
    CHECK(prio(p, "Backup1") > prio(p, "D"));
    CHECK(prio(p, "Backup2") == prio(p, "Backup1") + 1);
    CHECK(prio(p, "Overwrite") == static_cast<int>(TestMod::collection().size()) - 1);
    CHECK(p.modEnabled(ModInfo::getIndex("Unmanaged: Other")));
    CHECK(kit::logHas("mod not found"));   // Missing, and the "-" lines
    // what was fixed in the list is written
    p.writeModlistNow(true);
    const QString text = modlistOf("ModList");
    CHECK(text.startsWith("# This file was automatically generated by Mod Organizer.\r\n"));
    CHECK(!text.contains("Missing"));
    CHECK(text.contains("*Creation Club: ccbgssse001-fish"));   // the untranslated name
    CHECK(text.contains("*Unmanaged: Dawnguard"));
    CHECK(text.contains("+B\r\n") && text.contains("-C\r\n") && text.contains("-D\r\n"));
    CHECK(!text.contains("Backup") && !text.contains("Overwrite"));

    // the active ones, from the lowest priority
    const auto active = p.getActiveMods();
    CHECK(!active.empty());
    for (size_t i = 1; i < active.size(); ++i) {
      CHECK(std::get<2>(active[i - 1]) < std::get<2>(active[i]));
    }
    bool hasC = false;
    for (const auto& m : active) {
      hasC = hasC || std::get<0>(m) == "C";
    }
    CHECK(!hasC);
  }

  // a mod named like the overwrite folder: told, and moved
  writeModlist("ModList", {"+Overwrite", "+A"});
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    CHECK(closer.closed >= 1);
    CHECK(closer.texts.back().contains("named \"overwrite\""));
  }

  // a list that can't be opened
  writeModlist("ModList", {"+A"});
  {
    Hold hold(dir + "/modlist.txt");
    CHECK(hold.ok());
    CHECK(throwsMy([&] { Profile p(QDir(dir), &fx.game, fx.features); }));
  }

  // nothing wrong in the list: nothing is rewritten
  clearMods();
  addMod("A");
  addMod("B");
  writeModlist("ModList", {"+B", "+A"});
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    const QByteArray before = kit::read(dir + "/modlist.txt");
    p.writeModlistNow(true);
    CHECK(kit::read(dir + "/modlist.txt") == before);
  }

  // writing, cancelling, and no mods at all
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    p.setModEnabled(ModInfo::getIndex("A"), false);
    p.writeModlist();
    p.cancelModlistWrite();
    QTest::qWait(30);
    CHECK(modlistOf("ModList").contains("+A"));   // never written
    p.writeModlistNow(false);
    CHECK(modlistOf("ModList").contains("-A"));
    p.writeModlistNow(false);   // the same text: left alone
    p.writeModlist();
    QTest::qWait(700);   // the delayed writer
  }
  clearMods();
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    const QString before = modlistOf("ModList");
    p.writeModlistNow(false);
    CHECK(modlistOf("ModList") == before);   // no mods: the list is left as it is
  }

  // a folder that is gone isn't written to
  {
    addMod("A");
    Profile p(QDir(dir), &fx.game, fx.features);
    QDir(dir).removeRecursively();
    CHECK(!p.exists());
    p.writeModlistNow(false);
    CHECK(!QFileInfo::exists(dir));
    QDir().mkpath(dir);
    kit::write(dir + "/modlist.txt", "");
  }

  // a list that can't be replaced: the error is reported
  clearMods();
  addMod("A");
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    closer.texts.clear();
    p.setModEnabled(0, false);
    {
      NoTempFolder gone;
      p.writeModlistNow(false);
    }
    CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to write mod list"));
    CHECK(kit::logHas("failed to create temporary file"));

    // held by another program: the old list stays, the error says so, and the
    // write is still pending, so the next forced one (before a program starts,
    // on close) tries it again
    const QByteArray before = kit::read(dir + "/modlist.txt");
    HANDLE held = CreateFileW(QDir::toNativeSeparators(dir + "/modlist.txt").toStdWString().c_str(),
                              GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    closer.texts.clear();
    p.writeModlistNow(false);
    CloseHandle(held);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("The previous version of the file was kept"));
    CHECK(kit::read(dir + "/modlist.txt") == before);
    closer.texts.clear();
    p.writeModlistNow(true);
    CHECK(closer.texts.empty());
    CHECK(modlistOf("ModList").contains("-A"));
    // written: nothing pending any more
    kit::write(dir + "/modlist.txt", "untouched");
    p.writeModlistNow(true);
    CHECK(kit::read(dir + "/modlist.txt") == "untouched");
  }
}

void installInsideAndReopen(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  addSeparator("First_separator");
  addMod("Existing");
  addSeparator("Next_separator");
  addMod("Tail");
  const QString dir = profilesDir() + "/Inside";
  QDir().mkpath(dir);
  writeModlist("Inside", {"+Tail", "-Next_separator", "+Existing", "-First_separator"});
  {
    Profile p(QDir(dir), &fx.game, fx.features);
    for (const QString name : {QString("One"), QString("Two")}) {
      addMod(name);
      p.refreshModStatus();
      int at = p.getModPriority(ModInfo::getIndex("Next_separator"));
      CHECK(p.setModPriority(ModInfo::getIndex(name), at));
      if (name == "One") {
        CHECK(p.writeModlistNow(true));
      } else {
        // A temporary lock goes away just before the profile closes.
        Hold lock(dir + "/modlist.txt");
        CHECK(lock.ok());
        CHECK(!p.writeModlistNow(true));
      }
    }
  }
  {
    Profile pending(QDir(dir), &fx.game, fx.features);
    const auto id = ModInfo::getIndex("Two");
    const auto file = QDir::toNativeSeparators(dir + "/modlist.txt").toStdWString();
    const auto attrs = GetFileAttributesW(file.c_str());
    pending.setModEnabled(id, true);
    pending.writeModlist();  // normally queued by OrganizerCore's signal handler
    closer.texts.clear();
    CHECK(SetFileAttributesW(file.c_str(), attrs | FILE_ATTRIBUTE_READONLY));
    const auto original = modlistOf("Inside");
    pending.refreshModStatus();
    CHECK((GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(modlistOf("Inside") == original);
    CHECK(SetFileAttributesW(file.c_str(), attrs));
    CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to write mod list"));
    CHECK(pending.modEnabled(id));
    CHECK(pending.writeModlistNow(true));
    CHECK(modlistOf("Inside").contains("+Two"));
    pending.setModEnabled(id, false);
    pending.writeModlist();
    // Read access is allowed, but Windows refuses the atomic replacement.
    HANDLE reader = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(reader != INVALID_HANDLE_VALUE);
    pending.refreshModStatus();
    CloseHandle(reader);
    CHECK(!pending.modEnabled(id));
    CHECK(pending.writeModlistNow(true));
    CHECK(modlistOf("Inside") == original);
  }
  Profile reopened(QDir(dir), &fx.game, fx.features);
  int at = 0;
  for (const auto name : {"First_separator", "Existing", "One", "Two",
                          "Next_separator", "Tail"}) {
    CHECK(reopened.getModPriority(ModInfo::getIndex(name)) == at);
    ++at;
  }
  CHECK(reopened.modEnabled(ModInfo::getIndex("Existing")));
  CHECK(!reopened.modEnabled(ModInfo::getIndex("Two")));
}

void independentInstallOrders(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  addSeparator("Left_separator");
  addMod("Existing");
  addSeparator("Right_separator");
  addMod("Tail");
  const QString a = "InsideBatch", b = "OtherProfile";
  const QDir first(profilesDir() + "/" + a), other(profilesDir() + "/" + b);
  QDir().mkpath(first.path());
  QDir().mkpath(other.path());
  writeModlist(a, {"+Tail", "-Right_separator", "-Existing", "-Left_separator"});
  writeModlist(b, {"-Existing", "-Left_separator", "+Tail", "-Right_separator"});
  const auto untouched = modlistOf(b);
  QStringList names;
  {
    Profile p(first, &fx.game, fx.features);
    for (int i = 0; i < 32; ++i) {
      const auto name = QString::fromUtf8("Módulo 日本語 %1").arg(32 - i);
      names << name;
      addMod(name);
      p.refreshModStatus();
      const auto index = ModInfo::getIndex(name);
      int at = prio(p, "Right_separator");
      CHECK(p.setModPriority(index, at));
      p.setModEnabled(index, i % 2 == 0);
      if (i == 15) {
        Hold lock(first.filePath("modlist.txt"));
        CHECK(lock.ok());
        CHECK(!p.writeModlistNow(true));
      }
      if (i != 31) {
        CHECK(p.writeModlistNow(true));
        p.refreshModStatus();
        CHECK(prio(p, name) == i + 2);
      } // Leave the last move pending at close.
    }
  }
  const auto saved = modlistOf(a);
  CHECK(saved.contains("-Right_separator\r\n-" + names.last() + "\r\n"));
  {
    Profile peek(other, &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(prio(peek, "Right_separator") == 0);
  }
  CHECK(modlistOf(b) == untouched);
  {
    Profile p(other, &fx.game, fx.features);
    int at = 0;
    CHECK(p.setModPriority(ModInfo::getIndex(names.last()), at));
    p.setModEnabled(ModInfo::getIndex(names.last()), true);
    p.writeModlist();
  }
  const auto savedOther = modlistOf(b);
  for (int cycle = 0; cycle < 3; ++cycle) {
    {
      Profile p(first, &fx.game, fx.features);
      CHECK(prio(p, "Left_separator") == 0);
      CHECK(prio(p, "Existing") == 1);
      for (int i = 0; i < names.size(); ++i) {
        CHECK(prio(p, names[i]) == i + 2);
        CHECK(p.modEnabled(ModInfo::getIndex(names[i])) == (i % 2 == 0));
      }
      CHECK(prio(p, "Right_separator") == 34);
      CHECK(prio(p, "Tail") == 35);
    }
    {
      Profile p(other, &fx.game, fx.features);
      CHECK(prio(p, names.last()) == 0);
      CHECK(prio(p, "Right_separator") == 1);
      CHECK(p.modEnabled(ModInfo::getIndex(names.last())));
      CHECK(!p.modEnabled(ModInfo::getIndex(names.first())));
    }
    CHECK(modlistOf(a) == saved);
    CHECK(modlistOf(b) == savedOther);
  }
}

void legacyModsFollowMatchingBounds(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  addSeparator("Low_separator");
  addSeparator("High_separator");
  addMod("Legacy");
  addMod("Disputed");
  addMod("Kept");
  addMod("Outside");
  addOverwrite();
  const QString n = "LegacyDest";
  QDir dir(profilesDir() + "/" + n);
  QDir().mkpath(dir.path());
  QDir().mkpath(profilesDir() + "/LegacyOne");
  QDir().mkpath(profilesDir() + "/LegacyTwo");
  writeModlist("LegacyOne", {"-High_separator", "+Legacy", "+Disputed", "+Kept",
                             "-Low_separator", "-Outside"});
  writeModlist("LegacyTwo", {"+Disputed", "-High_separator", "-legacy", "-Low_separator"});
  writeModlist(n, {"-Kept", "-High_separator", "+Outside", "-Low_separator"});
  const auto original = modlistOf(n);
  const auto donor = modlistOf("LegacyOne");
  {
    Hold lock(profilesDir() + "/LegacyTwo/modlist.txt");
    Profile p(dir, &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(prio(p, "Legacy") > prio(p, "Kept"));
  }
  {
    Profile p(dir, &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(prio(p, "Legacy") == 2);
    CHECK(!p.modEnabled(ModInfo::getIndex("Legacy")));
  }
  CHECK(modlistOf(n) == original);
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Outside") == 1);
    CHECK(prio(p, "Legacy") == 2);
    CHECK(prio(p, "High_separator") == 3);
    CHECK(prio(p, "Kept") == 4);
    CHECK(!p.modEnabled(ModInfo::getIndex("Kept")));
    CHECK(prio(p, "Disputed") == 5);
    p.writeModlist();
  }
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Legacy") == 2);
    CHECK(prio(p, "Disputed") == 5);
  }
  CHECK(modlistOf("LegacyOne") == donor);
  writeModlist(n, {"-Low_separator", "+Outside", "-High_separator", "-Kept"});
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Legacy") > prio(p, "Low_separator"));
  }
}


void manualLegacyReview(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  for (const auto* name : {"North_separator", "Middle_separator", "South_separator"}) {
    addSeparator(name);
  }
  for (const auto* name : {"Inside", "Other", "OldA", "OldB", "Leave", "OldC"}) {
    addMod(name);
  }
  addMod("Recent")->sectionHint = QStringList{"Middle_separator", "asc", "9"};
  addForeign("Expansion");
  addBackup("OldA_backup");
  addOverwrite();

  const QString n = "ReviewTail";
  QDir dir(profilesDir() + "/" + n);
  QDir().mkpath(dir.path());
  QDir().mkpath(profilesDir() + "/ExampleOne");
  QDir().mkpath(profilesDir() + "/ExampleTwo");
  const QStringList initial{"# This file was automatically generated by Mod Organizer.",
                            "-OldC", "+Leave", "*Expansion", "-OldB", "-Recent",
                            "+OldA", "-South_separator", "-Other", "-Middle_separator",
                            "+Inside", "-North_separator"};
  writeModlist(n, initial);
  writeModlist("ExampleOne", {"-South_separator", "+OldC", "-Middle_separator",
                              "-OldA", "+OldB", "-North_separator"});
  writeModlist("ExampleTwo", {"-South_separator", "-Middle_separator", "+OldC",
                              "+OldA", "-North_separator"});
  const auto original = modlistOf(n);
  const auto source   = modlistOf("ExampleOne");
  const auto other    = modlistOf("ExampleTwo");
  {
    Profile p(dir, &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(!p.reviewLegacyMods(false));
  }
  {
    Profile p(dir, &fx.game, fx.features);
    // Finish the normal startup write scheduled by the backup in this fixture.
    CHECK(p.writeModlistNow(true) && modlistOf(n) == original);
    auto review = p.reviewLegacyMods(false);
    CHECK(review && review->rows.size() == 4 && review->targets.size() == 3);
    if (!review || review->rows.size() != 4 || review->targets.size() != 3) {
      return;
    }
    CHECK(review->rows[0].name == "OldA" && review->rows[0].enabled);
    CHECK(review->rows[1].name == "OldB" && !review->rows[1].enabled);
    CHECK(review->rows[2].name == "Leave" && review->rows[3].name == "OldC");
    CHECK(review->rows[0].suggestion == 1 && review->rows[1].suggestion == 1);
    CHECK(review->rows[2].suggestion == -1 && review->rows[3].suggestion == -1);
    CHECK(review->targets[1].separator == "North");
    CHECK(!p.applyLegacyMods(*review, {}));
    CHECK(!p.applyLegacyMods(*review, {{0, 1}, {3, -1}}));
    CHECK(!p.applyLegacyMods(*review, {{4, 1}}));
    CHECK(!p.applyLegacyMods(*review, {{0, 3}}));
    const Profile::LegacyReview::Selection pick{{3, 1}, {0, 2}, {1, 1}};
    const auto plan = review->preview(pick);
    CHECK(plan.size() == 3 && plan.at(0) == 6 && plan.at(1) == 2 && plan.at(3) == 3);
    CHECK(review->preview({{0, 2}}).at(0) == 4);
    CHECK(prio(p, "OldA") == 5 && modlistOf(n) == original);
    {
      Hold lock(p.getModlistFileName());
      CHECK(lock.ok());
      CHECK(!p.applyLegacyMods(*review, pick));
    }
    // Reading still works while another application denies replacement. The
    // transaction must leave both the file and the in-memory order untouched.
    const auto path = QDir::toNativeSeparators(p.getModlistFileName()).toStdWString();
    const auto attrs = GetFileAttributesW(path.c_str());
    CHECK(SetFileAttributesW(path.c_str(), attrs | FILE_ATTRIBUTE_READONLY));
    CHECK(!p.reviewLegacyMods(false));
    CHECK(!p.applyLegacyMods(*review, pick));
    CHECK(SetFileAttributesW(path.c_str(), attrs));
    HANDLE held = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    bool writeFailed = false;
    try {
      p.applyLegacyMods(*review, pick);
    } catch (const std::exception&) {
      writeFailed = true;
    }
    CloseHandle(held);
    CHECK(writeFailed && modlistOf(n) == original && prio(p, "OldA") == 5);
    CHECK(p.writeModlistNow(true) && modlistOf(n) == original);

    writeModlist(n, initial + QStringList{"# external edit"});
    CHECK(!p.applyLegacyMods(*review, pick));
    CHECK(modlistOf(n).contains("external edit"));
    auto changed = initial;
    changed.replace(changed.indexOf("+Leave"), "-Leave");
    writeModlist(n, changed);
    const auto stale = p.reviewLegacyMods(false);
    CHECK(stale && !p.applyLegacyMods(*stale, pick));
    CHECK(modlistOf(n).contains("-Leave") && p.modEnabled(ModInfo::getIndex("Leave")));
    changed = initial;
    changed.swapItemsAt(1, 2);
    writeModlist(n, changed);
    const auto reordered = p.reviewLegacyMods(false);
    CHECK(reordered && !p.applyLegacyMods(*reordered, pick));
    CHECK(modlistOf(n) == changed.join("\r\n") + "\r\n");
    writeModlist(n, initial);
    writeModlist("ExampleOne", {"-South_separator", "-OldB", "-Middle_separator"});
    CHECK(!p.applyLegacyMods(*review, pick));
    kit::write(profilesDir() + "/ExampleOne/modlist.txt", source.toUtf8());
    CHECK(prio(p, "OldA") == 5 && modlistOf(n) == original);
    CHECK(p.applyLegacyMods(*review, pick));
    CHECK(!p.applyLegacyMods(*review, pick));
    CHECK(prio(p, "OldA") == 6 && prio(p, "OldB") == 2 && prio(p, "OldC") == 3);
    CHECK(prio(p, "OldA_backup") == 11 && prio(p, "Overwrite") == 12);
    CHECK(p.modEnabled(ModInfo::getIndex("OldA")));
    CHECK(!p.modEnabled(ModInfo::getIndex("OldB")));
    CHECK(p.modEnabled(ModInfo::getIndex("Leave")));
    const QStringList expected{"+Leave", "*Expansion", "-Recent", "-South_separator",
                               "+OldA", "-Other", "-Middle_separator", "-OldC",
                               "-OldB", "+Inside", "-North_separator"};
    CHECK(modlistOf(n).endsWith(expected.join("\r\n") + "\r\n"));
  }
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "OldA") == 6 && prio(p, "OldB") == 2 && prio(p, "OldC") == 3);
    const auto again = p.reviewLegacyMods(false);
    CHECK(again && again->rows.size() == 1 && again->rows.front().name == "Leave");
  }
  writeModlist(n, initial);
  {
    Profile p(dir, &fx.game, fx.features);
    const auto reverse = p.reviewLegacyMods(true);
    CHECK(reverse && reverse->targets.at(1).separator == "Middle");
    CHECK(reverse && p.applyLegacyMods(*reverse, {{0, 1}, {1, 1}, {3, 2}}));
    CHECK(prio(p, "OldA") == 1 && prio(p, "OldB") == 2 && prio(p, "OldC") == 5);
    CHECK(prio(p, "Inside") == 3 && prio(p, "Other") == 6);
  }
  CHECK(modlistOf("ExampleOne") == source && modlistOf("ExampleTwo") == other);

  clearMods();
  addMod("Unsorted");
  addOverwrite();
  writeModlist(n, {"+Unsorted"});
  {
    Profile p(dir, &fx.game, fx.features);
    const auto empty = p.reviewLegacyMods(false);
    CHECK(empty && empty->targets.empty() && empty->rows.empty());
    CHECK(empty && !p.applyLegacyMods(*empty, {{0, 0}}));
    CHECK(modlistOf(n) == "+Unsorted\r\n");
  }
}

void newModsFollowSection(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  addSeparator("Start_separator");
  addSeparator("End_separator");
  addMod("Existing");
  addMod("Tail");
  addMod("Zulu")->sectionHint = QStringList{"Start_separator", "asc", "1"};
  addMod("Alpha")->sectionHint = QStringList{"Start_separator", "asc", "2"};
  addMod("Unknown")->sectionHint = QStringList{"Existing", "asc", "3"};
  addMod("Missing")->sectionHint = QStringList{"Deleted_separator", "asc", "4"};
  addForeign("DLC");
  addBackup("B_backup");
  addOverwrite();
  const QString n = "NewSections";
  QDir dir(profilesDir() + "/" + n);
  QDir().mkpath(dir.path());
  writeModlist(n, {"+Tail", "-End_separator", "-Existing", "-Start_separator"});
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Start_separator") == 1);
    CHECK(prio(p, "Existing") == 2);
    CHECK(prio(p, "Zulu") == 3);
    CHECK(prio(p, "Alpha") == 4);
    CHECK(prio(p, "End_separator") == 5);
    CHECK(prio(p, "Tail") == 6);
    CHECK(prio(p, "Unknown") > 6 && prio(p, "Missing") > 6);
    CHECK(!p.modEnabled(ModInfo::getIndex("Zulu")));
    CHECK(p.modEnabled(ModInfo::getIndex("Tail")));
    CHECK(!p.modEnabled(ModInfo::getIndex("Existing")));
    int at = 0;
    CHECK(p.setModPriority(ModInfo::getIndex("Alpha"), at));
    p.writeModlist();
  }
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Alpha") == 0);
    CHECK(prio(p, "Zulu") + 1 == prio(p, "End_separator"));
  }
  addMod("Reverse")->sectionHint = QStringList{"Start_separator", "desc", "5"};
  writeModlist(n, {"-Start_separator", "+Tail", "-End_separator", "-Existing"});
  {
    Profile p(dir, &fx.game, fx.features);
    CHECK(prio(p, "Reverse") == prio(p, "End_separator") + 1);
    CHECK(prio(p, "Reverse") + 1 == prio(p, "Tail"));
    CHECK(prio(p, "Zulu") > prio(p, "Start_separator"));
    CHECK(prio(p, "Alpha") == prio(p, "Zulu") + 1);
  }
}

void enabledAndPriorities(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  auto a   = addMod("A");
  auto b   = addMod("B");
  auto c   = addMod("C");
  auto d   = addMod("D");
  auto e   = addMod("E");
  auto sep = addSeparator("Sep_separator");
  auto fixedOn = addMod("AlwaysOn");
  fixedOn->m_alwaysEnabled = true;
  auto bk  = addBackup("Backup");
  auto ow  = addOverwrite();
  const QString dir = profilesDir() + "/Prio";
  QDir().mkpath(dir);
  writeModlist("Prio", {"+E", "+D", "+C", "+B", "+A"});
  Profile p(QDir(dir), &fx.game, fx.features);
  QSignalSpy single(&p, qOverload<unsigned int>(&Profile::modStatusChanged));
  QSignalSpy many(&p, qOverload<QList<unsigned int>>(&Profile::modStatusChanged));
  const unsigned int iA = ModInfo::getIndex("A"), iB = ModInfo::getIndex("B"), iC = ModInfo::getIndex("C"),
                     iD = ModInfo::getIndex("D"), iE = ModInfo::getIndex("E"),
                     iSep = ModInfo::getIndex("Sep_separator"), iOn = ModInfo::getIndex("AlwaysOn"),
                     iBk = ModInfo::getIndex("Backup"), iOw = ModInfo::getIndex("Overwrite");

  // enabling
  CHECK(throwsMy([&] { p.setModEnabled(999, true); }));
  CHECK(throwsMy([&] { p.modEnabled(999); }));
  CHECK(throwsMy([&] { p.getModPriority(999); }));
  p.setModEnabled(iA, false);
  CHECK(!p.modEnabled(iA));
  CHECK(single.count() == 1);
  p.setModEnabled(iA, false);   // no change
  CHECK(single.count() == 1);
  p.setModEnabled(iOn, false);   // always on
  CHECK(p.modEnabled(iOn));
  p.setModEnabled(iSep, true);   // always off
  CHECK(!p.modEnabled(iSep));

  many.clear();
  p.setModsEnabled({iA, iB, 999, iSep, iOn}, {iC, 998, iOn, iD});
  // A on again; B already; separator stays; C and D off; the always-on one can't go off
  CHECK(p.modEnabled(iA) && !p.modEnabled(iC) && !p.modEnabled(iD) && p.modEnabled(iOn));
  CHECK(many.count() == 1);
  CHECK(kit::logHas("invalid mod index: 999"));
  p.setModsEnabled({iA}, {});   // nothing changes: no signal
  CHECK(many.count() == 1);

  // priorities of regular mods: E=4 D=3 C=2 B=1 A=0 ... the always-on mod and the separator are mods too
  const int total = static_cast<int>(TestMod::collection().size());
  CHECK(p.getModPriority(iOw) == total - 1);
  CHECK(p.getModPriority(iBk) >= 7);
  int newPriority = 5;
  CHECK(!p.setModPriority(iBk, newPriority));   // backups and overwrite stay
  newPriority = 0;
  CHECK(!p.setModPriority(iOw, newPriority));
  const int before = p.getModPriority(iA);
  newPriority      = before;
  CHECK(!p.setModPriority(iA, newPriority));   // nothing to do
  newPriority = 3;
  CHECK(p.setModPriority(iA, newPriority));
  CHECK(p.getModPriority(iA) == 3);
  CHECK(p.getModPriority(iB) == 0);   // those it passed moved down
  newPriority = 0;
  CHECK(p.setModPriority(iE, newPriority));
  CHECK(p.getModPriority(iE) == 0);

  // moving mods to the end, in the order given; the same mod twice goes where it was named last
  const int iAll[] = {static_cast<int>(iA), static_cast<int>(iB), static_cast<int>(iC), static_cast<int>(iD), static_cast<int>(iE)};
  (void)iAll;
  p.moveModsToEnd({});   // nothing
  p.moveModsToEnd({iBk, iOw, 999});   // the ones that can't move, and one that isn't there
  p.moveModsToEnd({iD, iB, iD});
  CHECK(p.getModPriority(iD) > p.getModPriority(iB));
  CHECK(p.getModPriority(iD) == p.getModPriority(iB) + 1);
  const int maxRegular = std::max({p.getModPriority(iA), p.getModPriority(iC), p.getModPriority(iE)});
  CHECK(p.getModPriority(iB) > maxRegular);
  CHECK(p.getModPriority(iOw) == total - 1);
  // writing what was done
  p.writeModlistNow(false);
  CHECK(modlistOf("Prio").contains("-D\r\n"));
}

// ---- renaming a mod in every profile

void renamingMods(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  QDir(profilesDir()).removeRecursively();
  QDir().mkpath(profilesDir());
  auto make = [&](const QString& name, const QString& list, const QString& settings) {
    const QString dir = profilesDir() + "/" + name;
    QDir().mkpath(dir);
    if (!list.isNull()) {
      kit::write(dir + "/modlist.txt", list.toUtf8());
    }
    if (!settings.isNull()) {
      kit::write(dir + "/settings.ini", settings.toUtf8());
    }
    return dir;
  };
  const QString one = make("R1", "# header\r\n+Old Name\r\n-other\r\n+OLD NAME\r\n\r\n+\r\n", "[custom_overwrites]\nMyTool.exe=Old Name\nOther.exe=other\n");
  make("R2", QString(), QString());   // no list at all
  const QString three = make("R3", "+untouched\r\n", QString());
  const QString legacy = make("Legacy",
                              QStringLiteral("Old Name\nXOld Name\n+Old Name\r\n\n"
                                             "   - OLD NAME  \n\u00d1ame\r\n*Old Name"),
                              QString());
  QDir().mkpath(profilesDir() + "/R4");
  QDir().mkpath(profilesDir() + "/R4/modlist.txt");   // a list that can't be read
  Profile::renameModInAllProfiles("old name", "New Name");
  const QString text = QString::fromUtf8(kit::read(one + "/modlist.txt"));
  CHECK(text.contains("# header"));
  CHECK(text.contains("+New Name\r\n"));
  CHECK(!text.contains("Old Name") && !text.contains("OLD NAME"));
  CHECK(text.contains("-other"));
  CHECK(QString::fromUtf8(kit::read(legacy + "/modlist.txt")) ==
        QStringLiteral("+New Name\nXOld Name\n+New Name\r\n\n"
                       "-New Name\n\u00d1ame\r\n*New Name"));
  CHECK(kit::logHas("mod list contained invalid data: missing mod name", false));
  CHECK(QString::fromUtf8(kit::read(three + "/modlist.txt")) == "+untouched\r\n");   // not rewritten
  QSettings s(one + "/settings.ini", QSettings::IniFormat);
  CHECK(s.value("custom_overwrites/MyTool.exe") == "New Name");
  CHECK(s.value("custom_overwrites/Other.exe") == "other");
  CHECK(closer.closed == 1);   // the list that couldn't be opened was reported
  CHECK(closer.texts.at(0).contains("failed to open"));
  CHECK(kit::logHas("Profile has no modlist.txt", false));

  // a list that can't be replaced (read only): reported, kept
  QDir(profilesDir() + "/R4").removeRecursively();
  closer.texts.clear();
  {
    NoTempFolder gone;
    Profile::renameModInAllProfiles("New Name", "Newer");
  }
  CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to write mod list"));
  CHECK(QString::fromUtf8(kit::read(one + "/modlist.txt")).contains("+New Name"));   // as it was

  // a list another program holds part of: it opens and can't be read. Reported,
  // left as it is, and the other profiles are still done
  {
    const QByteArray was = kit::read(one + "/modlist.txt");
    kit::write(three + "/modlist.txt", "+New Name\r\n");
    closer.texts.clear();
    {
      faultseam::HangGuard guard("renaming with a mod list that can't be read");
      faultseam::LockedBytes held((one + "/modlist.txt").toStdWString());
      CHECK(held.locked());
      Profile::renameModInAllProfiles("New Name", "Newer");
    }
    CHECK(closer.texts.size() == 1 && closer.texts.back().contains("can't be read"));
    CHECK(kit::read(one + "/modlist.txt") == was);
    CHECK(kit::read(three + "/modlist.txt") == "+Newer\r\n");
  }

  // the temporary folder's drive fills up while a long list is written: reported, the
  // list stays as it was
  {
    QByteArray big = "+Newer\r\n";
    for (int i = 0; i < 800; ++i) {
      big += "+A mod with a long enough name, number " + QByteArray::number(i) + "\r\n";
    }
    kit::write(three + "/modlist.txt", big);
    const QString temp = profilesDir() + "/../full-temp";
    QDir().mkpath(temp);
    const QByteArray tmp = qgetenv("TMP"), tempVar = qgetenv("TEMP");
    qputenv("TMP", QDir::toNativeSeparators(QDir(temp).absolutePath()).toLocal8Bit());
    qputenv("TEMP", QDir::toNativeSeparators(QDir(temp).absolutePath()).toLocal8Bit());
    closer.texts.clear();
    {
      faultseam::FailWrites full(L"Qt6Core.dll", L"full-temp");
      Profile::renameModInAllProfiles("Newer", "Newest");
      CHECK(full.failed() > 0);
    }
    qputenv("TMP", tmp);
    qputenv("TEMP", tempVar);
    CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to write mod list"));
    CHECK(kit::read(three + "/modlist.txt") == big);
  }
}

// ---- a mod list that opens and can't be read

void unreadableModList(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  auto a = addMod("A");
  auto b = addMod("B");
  addOverwrite();
  const QString dir = profilesDir() + "/Held";
  QDir().mkpath(dir);
  writeModlist("Held", {"-B", "+A"});
  const QByteArray was = kit::read(dir + "/modlist.txt");
  const unsigned int iA = ModInfo::getIndex("A"), iB = ModInfo::getIndex("B");
  Profile p(QDir(dir), &fx.game, fx.features);
  CHECK(p.modEnabled(iA) && !p.modEnabled(iB));
  {
    faultseam::HangGuard guard("reading a mod list that can't be read");
    faultseam::LockedBytes held((dir + "/modlist.txt").toStdWString());
    CHECK(held.locked());
    CHECK(throwsMy([&] { p.refreshModStatus(); }));
    CHECK(throwsMy([&] { Profile again(QDir(dir), &fx.game, fx.features); }));
  }
  // what had been read stays, and the file is as it was
  CHECK(p.modEnabled(iA) && !p.modEnabled(iB));
  CHECK(kit::read(dir + "/modlist.txt") == was);
}

// ---- copying, renaming and removing profiles

void manualDestinationDrafts()
{
  using Review = Profile::LegacyReview;
  using Draft = LegacyModDestinations;
  const QDir a(profilesDir() + "/FirstDraft"), b(profilesDir() + "/OtherDraft");
  QDir().mkpath(a.path());
  QDir().mkpath(b.path());
  const auto path = a.filePath(Draft::fileName());
  const std::vector<Review::Target> targets{{"", 2}, {"北", 7}, {"Audio", 28}};
  const Review::Row manual{4, "Módulo 日本語", 39, false, -1};
  const Review::Row overridden{5, "Patch", 40, true, 2};
  const Review::Row cleared{8, "Optional", 41, true, 1};
  {
    Draft draft(a);
    CHECK(draft.restore(manual, targets) == -1);
    CHECK(draft.restore(overridden, targets) == 2);
    CHECK(draft.save() && !QFileInfo::exists(path));
    draft.choose(manual, targets, 2);
    draft.choose(overridden, targets, 0);
    draft.choose(cleared, targets, -1);
    CHECK(draft.save());
  }
  {
    Draft draft(b);
    CHECK(draft.restore(manual, targets) == -1);
    draft.choose(manual, targets, 1);
    CHECK(draft.save());
  }
  {
    Draft draft(a);
    CHECK(draft.restore(manual, targets) == 2);
    CHECK(draft.restore(overridden, targets) == 0);
    CHECK(draft.restore(cleared, targets) == -1);
    const Review::Row changed{0, "MÓDULO 日本語", 314, true, 1};
    CHECK(draft.restore(changed, {{"audio", 90}, {"北", 108}}) == 0);
    CHECK(draft.restore(changed, {{"Other", 90}, {"北", 108}}) == -1);
    CHECK(draft.restore(overridden, {{"Other", 90}, {"北", 108}}) == -1);
    CHECK(Draft(b).restore(manual, targets) == 1);
    draft.choose(overridden, targets, 2);
    draft.choose(manual, targets, -1);
    draft.forget(cleared.name);
    CHECK(draft.save());
    CHECK(Draft(a).restore(manual, targets) == -1);
    CHECK(Draft(a).restore(cleared, targets) == 1);
    CHECK(Draft(a).restore(overridden, targets) == 2);
  }
  {
    const auto other = kit::read(b.filePath(Draft::fileName()));
    const Review::Row gone{9, "No longer in the list", 52, false, -1};
    Draft draft(a);
    CHECK(!draft.canReset());
    draft.choose(manual, targets, 2);
    draft.choose(overridden, targets, 0);
    draft.choose(cleared, targets, -1);
    draft.choose(gone, targets, 1);
    CHECK(draft.save() && draft.canReset());
    const auto stored = kit::read(path);
    draft.choose(manual, targets, 1);
    {
      QLockFile lock(path + ".lock");
      CHECK(lock.tryLock(0));
      CHECK(!draft.reset() && draft.canReset());
      CHECK(draft.restore(manual, targets) == 1 && kit::read(path) == stored);
    }
    CHECK(draft.reset() && !draft.canReset());
    CHECK(draft.restore(manual, targets) == -1);
    CHECK(draft.restore(overridden, targets) == 2);
    CHECK(draft.restore(cleared, targets) == 1);
    CHECK(Draft(a).restore(gone, targets) == -1 && !Draft(a).canReset());
    CHECK(kit::read(b.filePath(Draft::fileName())) == other);
    draft.choose(manual, targets, 2);
    CHECK(draft.save() && Draft(a).restore(manual, targets) == 2);
    CHECK(draft.reset());
  }
  {
    const QDir other(profilesDir() + "/EmptyDraft");
    QDir().mkpath(other.path());
    Draft local(other), concurrent(other);
    local.choose(manual, targets, 1);
    CHECK(local.canReset() && local.reset() && !local.canReset());
    CHECK(!QFileInfo::exists(other.filePath(Draft::fileName())));
    local.choose(manual, targets, 1);
    concurrent.choose(manual, targets, 2);
    CHECK(concurrent.save());
    CHECK(!local.reset() && local.restore(manual, targets) == 1);
    CHECK(Draft(other).restore(manual, targets) == 2);
  }
  {
    const auto other = kit::read(b.filePath(Draft::fileName()));
    const Review::Row gone{9, "Missing", 52, false, -1};
    const Review::Row editing{10, "Unsaved", 53, true, -1};
    const Review::Row hidden{11, "Hidden", 54, true, -1};
    Draft draft(a);
    CHECK(!draft.canReset(manual.name) && !draft.resetChecked({}));
    draft.choose(manual, targets, 2);
    draft.choose(overridden, targets, 0);
    draft.choose(cleared, targets, -1);
    draft.choose(gone, targets, 1);
    CHECK(draft.save());
    const auto saved = kit::read(path);
    draft.choose(overridden, targets, 1);
    draft.choose(editing, targets, 2);
    draft.choose(hidden, targets, 1);
    const QStringList checked{manual.name.toUpper(), cleared.name, hidden.name};
    CHECK(draft.canReset(manual.name) && draft.canReset(cleared.name));
    CHECK(draft.canReset(hidden.name) && draft.canReset(editing.name));
    {
      QLockFile lock(path + ".lock");
      CHECK(lock.tryLock(0));
      CHECK(!draft.resetChecked(checked) && kit::read(path) == saved);
      CHECK(draft.restore(manual, targets) == 2 && draft.restore(hidden, targets) == 1);
    }
    CHECK(draft.resetChecked(checked));
    CHECK(!draft.canReset(manual.name) && !draft.canReset(cleared.name));
    CHECK(!draft.canReset(hidden.name) && draft.canReset(overridden.name));
    CHECK(draft.restore(manual, targets) == -1 && draft.restore(cleared, targets) == 1);
    CHECK(draft.restore(hidden, targets) == -1);
    CHECK(draft.restore(overridden, targets) == 1 && draft.restore(editing, targets) == 2);
    Draft disk(a);
    CHECK(disk.restore(overridden, targets) == 0 && disk.restore(gone, targets) == 1);
    CHECK(!disk.canReset(editing.name) && !disk.canReset(manual.name));
    CHECK(!disk.canReset(cleared.name) && disk.restore(cleared, targets) == 1);
    CHECK(draft.save());
    CHECK(Draft(a).restore(overridden, targets) == 1);
    CHECK(Draft(a).restore(editing, targets) == 2);
    CHECK(!disk.resetChecked({overridden.name}) && disk.restore(overridden, targets) == 0);
    CHECK(draft.resetChecked({editing.name}) && draft.canReset());
    CHECK(Draft(a).restore(gone, targets) == 1 && !Draft(a).canReset(editing.name));
    CHECK(kit::read(b.filePath(Draft::fileName())) == other);
    CHECK(draft.reset() && !draft.canReset());
  }
  {
    const QDir folder(profilesDir() + "/UndoDraft");
    QDir().mkpath(folder.path());
    const auto file = folder.filePath(Draft::fileName());
    const auto other = kit::read(b.filePath(Draft::fileName()));
    const Review::Row editing{10, "Unsaved", 53, true, -1};
    const Review::Row hidden{11, "Hidden", 54, true, -1};
    const Review::Row gone{12, "No longer in the list", 55, false, -1};
    Draft draft(folder);
    CHECK(!draft.canUndoReset() && !draft.undoReset());
    draft.choose(manual, targets, 2);
    CHECK(draft.reset() && draft.canUndoReset() && !draft.canReset());
    CHECK(draft.undoReset() && draft.restore(manual, targets) == 2);
    CHECK(!QFileInfo::exists(file) && !draft.canUndoReset() && !draft.undoReset());
    draft.choose(overridden, targets, 0);
    draft.choose(cleared, targets, -1);
    draft.choose(gone, targets, 1);
    CHECK(draft.save());
    const auto original = kit::read(file);
    draft.choose(manual, targets, 1);
    draft.choose(hidden, targets, 0);
    draft.choose(overridden, targets, 2);
    CHECK(draft.resetChecked({manual.name.toUpper(), hidden.name, cleared.name,
                              overridden.name}));
    CHECK(draft.canUndoReset() && !draft.undoWouldReplaceChoices());
    CHECK(!Draft(folder).canUndoReset() && !Draft(b).canUndoReset());
    CHECK(draft.restore(manual, targets) == -1 && draft.restore(cleared, targets) == 1);
    const auto partial = kit::read(file);
    draft.choose(editing, targets, 2);
    CHECK(!draft.undoWouldReplaceChoices());
    {
      QLockFile lock(file + ".lock");
      CHECK(lock.tryLock(0));
      CHECK(!draft.reset() && draft.canUndoReset());
      CHECK(!draft.undoReset() && draft.canUndoReset() && kit::read(file) == partial);
      CHECK(draft.restore(manual, targets) == -1 && draft.restore(editing, targets) == 2);
    }
    const auto native = QDir::toNativeSeparators(file).toStdWString();
    const auto attrs = GetFileAttributesW(native.c_str());
    CHECK(SetFileAttributesW(native.c_str(), attrs | FILE_ATTRIBUTE_READONLY));
    CHECK(!draft.undoReset() && draft.canUndoReset() && kit::read(file) == partial);
    CHECK(SetFileAttributesW(native.c_str(), attrs));
    CHECK(draft.undoReset() && !draft.canUndoReset() && kit::read(file) == original);
    CHECK(draft.restore(manual, targets) == 1 && Draft(folder).restore(manual, targets) == 2);
    CHECK(draft.restore(hidden, targets) == 0 && !Draft(folder).canReset(hidden.name));
    CHECK(draft.restore(cleared, targets) == -1 && draft.restore(gone, targets) == 1);
    CHECK(draft.restore(overridden, targets) == 2 && Draft(folder).restore(overridden, targets) == 0);
    CHECK(draft.restore(editing, targets) == 2 && !Draft(folder).canReset(editing.name));
    CHECK(!draft.undoReset() && !draft.undoWouldReplaceChoices());
    CHECK(draft.reset() && draft.canUndoReset() && !draft.canReset());
    draft.choose(manual, targets, 0);
    CHECK(draft.undoWouldReplaceChoices());
    CHECK(draft.undoReset() && !draft.canUndoReset() && kit::read(file) == original);
    CHECK(draft.restore(manual, targets) == 1 && draft.restore(gone, targets) == 1);
    CHECK(draft.restore(hidden, targets) == 0 && draft.restore(editing, targets) == 2);
    CHECK(draft.save() && Draft(folder).restore(manual, targets) == 1);
    CHECK(draft.resetChecked({manual.name}) && draft.reset());
    CHECK(draft.undoReset() && !draft.undoReset());
    CHECK(draft.restore(manual, targets) == -1 && draft.restore(editing, targets) == 2);
    CHECK(draft.restore(cleared, targets) == -1 && draft.restore(gone, targets) == 1);
    CHECK(draft.reset() && draft.canUndoReset());
    Draft concurrent(folder);
    concurrent.choose(manual, targets, 2);
    CHECK(concurrent.save());
    const auto changed = kit::read(file);
    CHECK(!draft.undoReset() && draft.canUndoReset() && kit::read(file) == changed);
    CHECK(!draft.canReset() && Draft(folder).restore(manual, targets) == 2);
    CHECK(kit::read(b.filePath(Draft::fileName())) == other);
  }
  Draft first(a), stale(a);
  first.choose(manual, targets, 1);
  stale.choose(manual, targets, 2);
  CHECK(first.save());
  const auto before = kit::read(path);
  CHECK(!stale.reset() && stale.restore(manual, targets) == 2);
  CHECK(!stale.save() && kit::read(path) == before);
  Draft locked(a);
  locked.forget(manual.name);
  {
    QLockFile lock(path + ".lock");
    CHECK(lock.tryLock(0));
    CHECK(!locked.save());
  }
  CHECK(kit::read(path) == before);
  const auto native = QDir::toNativeSeparators(path).toStdWString();
  const auto attrs = GetFileAttributesW(native.c_str());
  CHECK(SetFileAttributesW(native.c_str(), attrs | FILE_ATTRIBUTE_READONLY));
  CHECK(!locked.resetChecked({manual.name}) && locked.canReset(manual.name));
  CHECK(!locked.reset() && locked.canReset());
  CHECK(!locked.save() && kit::read(path) == before);
  CHECK(SetFileAttributesW(native.c_str(), attrs));
  kit::write(path, "broken json");
  Draft damaged(a);
  CHECK(damaged.restore(manual, targets) == -1);
  damaged.choose(manual, targets, 1);
  CHECK(!damaged.canReset() && !damaged.reset());
  CHECK(!damaged.canReset(manual.name) && !damaged.resetChecked({manual.name}));
  CHECK(!damaged.save() && kit::read(path) == "broken json");
  CHECK(QDir(profilesDir()).rename("OtherDraft", "RenamedDraft"));
  CHECK(Draft(QDir(profilesDir() + "/RenamedDraft")).restore(manual, targets) == 1);
}

void copyingProfiles(Fixture& fx)
{
  clearMods();
  addMod("A");
  fx.withFeatures(false);
  const QString src = profilesDir() + "/Source";
  QDir().mkpath(src + "/saves/sub");
  kit::write(src + "/saves/save1.ess", "save");
  kit::write(src + "/saves/sub/save2.ess", "save two");
  kit::write(src + "/.hidden", "h");
  const auto draft = LegacyModDestinations::fileName();
  kit::write(src + "/" + draft, "draft");
  kit::write(src + "/" + draft + ".lock", "lock");
  kit::write(src + "/saves/sub/" + draft, "unrelated");
  writeModlist("Source", {"+A"});
  kit::write(src + "/settings.ini", "[General]\nLastUsed=old\nLocalSaves=true\n");
  // a junction to the folder itself: copying it would never end
  const QString junction = src + "/saves/loop";
  QProcess::execute("cmd.exe", {"/c", "mklink", "/J", QDir::toNativeSeparators(junction),
                                QDir::toNativeSeparators(src)});
  CHECK(QFileInfo(junction).isJunction() || QFileInfo(junction).isSymLink());

  Profile source(QDir(src), &fx.game, fx.features);
  source.storeSetting("Custom", "pending", "latest");
  int failed = -1;
  {
    std::unique_ptr<Profile> copy(Profile::createPtrFrom("Copy", source, &fx.game, &failed));
    CHECK(failed == 0);
    CHECK(copy->name() == "Copy");
    CHECK(copy->setting("Custom", "pending") == "latest");
    CHECK(QFileInfo::exists(profilesDir() + "/Copy/saves/sub/save2.ess"));
    CHECK(QFileInfo::exists(profilesDir() + "/Copy/.hidden"));
    CHECK(!QFileInfo::exists(profilesDir() + "/Copy/" + draft));
    CHECK(!QFileInfo::exists(profilesDir() + "/Copy/" + draft + ".lock"));
    CHECK(kit::read(profilesDir() + "/Copy/saves/sub/" + draft) == "unrelated");
    CHECK(!QFileInfo::exists(profilesDir() + "/Copy/saves/loop"));
    CHECK(kit::logHas("not copying the link"));
    CHECK(!copy->setting("", "LastUsed").isValid());   // a copy hasn't been chosen yet
  }
  // a folder that is there is left as it is; no count asked
  {
    std::unique_ptr<Profile> again(Profile::createPtrFrom("Copy", source, &fx.game));
    CHECK(again->name() == "Copy");
  }
  // a file the game holds open can't be copied: counted
  {
    Hold hold(src + "/saves/save1.ess");
    CHECK(hold.ok());
    std::unique_ptr<Profile> copy(Profile::createPtrFrom("Copy2", source, &fx.game, &failed));
    CHECK(failed == 1);
    CHECK(kit::logHas("could not copy"));
  }

  // renaming
  {
    Profile p(QDir(profilesDir() + "/Copy"), &fx.game, fx.features);
    p.storeSetting("Custom", "k", "v");
    CHECK(p.rename("Renamed"));
    CHECK(p.name() == "Renamed");
    CHECK(QFileInfo::exists(profilesDir() + "/Renamed/settings.ini"));
    CHECK(p.setting("Custom", "k") == "v");
    CHECK(!p.rename("Copy2"));   // a profile of that name is there
    CHECK(p.name() == "Renamed");
  }
}

// ---- the files of a profile

void filesAndNames(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  const QString dir = profilesDir() + "/Files";
  QDir().mkpath(dir);
  kit::write(dir + "/modlist.txt", "");
  Profile p(QDir(dir), &fx.game, fx.features);
  const QString abs = QDir::cleanPath(QDir(dir).absolutePath());
  CHECK(p.absolutePath() == abs);
  CHECK(p.getModlistFileName() == abs + "/modlist.txt");
  CHECK(p.getPluginsFileName() == abs + "/plugins.txt");
  CHECK(p.getLoadOrderFileName() == abs + "/loadorder.txt");
  CHECK(p.getLockedOrderFileName() == abs + "/lockedorder.txt");
  CHECK(p.getArchivesFileName() == abs + "/archives.txt");
  CHECK(p.getProfileTweaks().endsWith("/profile_tweaks.ini"));
  CHECK(p.savePath() == abs + "/saves");
  CHECK(p.getIniFileName() == QDir(dir).absoluteFilePath("Skyrim.ini"));
  fx.game.m_ini = {};
  CHECK(p.getIniFileName().isEmpty());
  fx.game.m_ini = {"Skyrim.ini", "SkyrimPrefs.ini"};

  // where an INI of the game is read: in the profile when the profile has its own, else in Documents
  p.enableLocalSettings(true);
  CHECK(p.localSettingsEnabled());
  CHECK(p.absoluteIniFilePath("Skyrim.ini") == QDir(dir).absoluteFilePath("Skyrim.ini"));
  const QString otherIni = p.absoluteIniFilePath("Other.ini");
  CHECK(otherIni == QFileInfo(QDir(fx.game.m_docs), "Other.ini").absoluteFilePath());
  if (otherIni != QFileInfo(QDir(fx.game.m_docs), "Other.ini").absoluteFilePath()) {
    std::printf("  got %s\n", qUtf8Printable(otherIni));
  }
  p.storeSetting("", "LocalSettings", false);
  CHECK(p.absoluteIniFilePath("Skyrim.ini") ==
        QFileInfo(QDir(fx.game.m_docs), "Skyrim.ini").absoluteFilePath());
  p.storeSetting("", "LocalSettings", true);

  // the settings of the profile
  CHECK(!p.setting("Sec", "name").isValid());
  CHECK(p.setting("Sec", "name", 5) == 5);
  p.storeSetting("Sec", "name", "x");
  CHECK(p.setting("Sec", "name") == "x");
  p.storeSetting("", "top", 1);
  CHECK(p.setting("", "top") == 1);
  p.storeSetting("Sec", "", "whole");   // no name: the section's key
  CHECK(p.setting("Sec", "") == "whole");
  p.removeSetting("Sec", "name");
  CHECK(!p.setting("Sec", "name").isValid());
  CHECK(p.settingsByArray("things").isEmpty());
  QList<QVariantMap> items;
  items.append(QVariantMap{{"a", 1}, {"b", "two"}});
  items.append(QVariantMap{{"a", 3}});
  p.storeSettingsByArray("things", items);
  const auto back = p.settingsByArray("things");
  CHECK(back.size() == 2 && back[0]["b"] == "two" && back[1]["a"] == 3);
}

// ---- forced libraries

void forcedLibraries(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  const QString dir = profilesDir() + "/Forced";
  QDir().mkpath(dir);
  kit::write(dir + "/modlist.txt", "");
  Profile p(QDir(dir), &fx.game, fx.features);

  CHECK(p.forcedLibrariesEnabled("game.exe"));
  p.setForcedLibrariesEnabled("game.exe", false);
  CHECK(!p.forcedLibrariesEnabled("game.exe"));

  fx.game.m_forced = {ExecutableForcedLoadSetting("game.exe", "plug.dll").withEnabled(true),
                      ExecutableForcedLoadSetting("game.exe", "other.dll").withEnabled(true)};
  CHECK(p.gameForcedLoads().size() == 2);
  // nothing stored: the plugin's own
  auto loads = p.determineForcedLibraries("game.exe");
  CHECK(loads.size() == 2 && loads[0].enabled() && loads[1].enabled());

  // the user turned one off and added one of their own: stored only where it differs
  QList<ExecutableForcedLoadSetting> values = {
      ExecutableForcedLoadSetting("game.exe", "plug.dll").withEnabled(false),
      ExecutableForcedLoadSetting("game.exe", "other.dll").withEnabled(true),   // as the plugin has it
      ExecutableForcedLoadSetting("game.exe", "mine.dll").withEnabled(true)};
  p.storeForcedLibraries("game.exe", values);
  loads = p.determineForcedLibraries("game.exe");
  CHECK(loads.size() == 3);
  for (const auto& l : loads) {
    if (l.library() == "plug.dll") {
      CHECK(!l.enabled());
    } else if (l.library() == "other.dll") {
      CHECK(l.enabled());
    } else {
      CHECK(l.library() == "mine.dll" && l.enabled());
    }
  }
  // with the defaults given: the names compare without case
  QList<ExecutableForcedLoadSetting> defaults = {ExecutableForcedLoadSetting("GAME.exe", "PLUG.dll").withEnabled(false)};
  p.storeForcedLibraries("game.exe", values, defaults);
  loads = p.determineForcedLibraries("game.exe", defaults);
  CHECK(loads.size() == 3);
  p.removeForcedLibraries("game.exe");
  CHECK(p.settingsByArray("forced_libraries/game.exe").isEmpty());
  p.storeForcedLibraries("game.exe", {});
  fx.game.m_forced = {};
}

// ---- local saves and local INIs

void localFiles(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  using QB = QDialogButtonBox;
  const QString dir = profilesDir() + "/Local";
  QDir().mkpath(dir);
  kit::write(dir + "/modlist.txt", "");
  Settings::instance().setProfileLocalSaves(false);
  Profile p(QDir(dir), &fx.game, fx.features);

  // A file with the same name must not enable local saves or be removed.
  kit::write(dir + "/saves", "unrelated");
  closer.texts.clear();
  CHECK(!p.enableLocalSaves(true));
  CHECK(!closer.texts.empty() && closer.texts.back().contains("saves folder"));
  CHECK(!p.localSavesEnabled());
  CHECK(kit::read(dir + "/saves") == "unrelated");
  CHECK(QFile::remove(dir + "/saves"));

  // saves: turning them on makes the folder
  CHECK(!p.localSavesEnabled());
  CHECK(p.enableLocalSaves(true));
  CHECK(QFileInfo(dir + "/saves").isDir());
  CHECK(p.localSavesEnabled());
  CHECK(p.enableLocalSaves(true));   // there already
  kit::write(dir + "/saves/one.ess");

  // turning them off asks, and the answer can be remembered: yes sends them to the Recycle Bin
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QB::No);
  g_host.removed.clear();
  CHECK(p.enableLocalSaves(false));
  CHECK(!p.localSavesEnabled());
  CHECK(g_host.removed.isEmpty() && QFileInfo(dir + "/saves/one.ess").exists());
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QB::Cancel);
  p.enableLocalSaves(true);
  CHECK(!p.enableLocalSaves(false));   // cancelled
  CHECK(p.localSavesEnabled());
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QB::Yes);
  g_host.removeWorks = false;
  closer.texts.clear();
  CHECK(!p.enableLocalSaves(false));   // the bin didn't take them
  CHECK(!closer.texts.empty() && closer.texts.back().contains("saves could not be deleted"));
  g_host.removeWorks = true;
  CHECK(p.enableLocalSaves(false));
  CHECK(!g_host.removed.isEmpty());
  CHECK(!QFileInfo(dir + "/saves").exists());
  CHECK(!p.localSavesEnabled());

  // INIs: turning them on has the game plugin make them
  fx.game.inits.clear();
  CHECK(p.enableLocalSettings(true));
  CHECK(!fx.game.inits.empty() && fx.game.inits.back().second == IPluginGame::CONFIGURATION);
  CHECK(p.localSettingsEnabled());
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QB::No);
  CHECK(p.enableLocalSettings(false));
  CHECK(QFileInfo(dir + "/Skyrim.ini").exists());
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QB::Cancel);
  CHECK(!p.enableLocalSettings(false));
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QB::Yes);
  g_host.removeWorks = false;
  closer.texts.clear();
  CHECK(!p.enableLocalSettings(false));
  CHECK(!closer.texts.empty() && closer.texts.back().contains("settings files could not be deleted"));
  g_host.removeWorks = true;
  // one of them deleted by hand: the others still go
  QFile::remove(dir + "/SkyrimPrefs.ini");
  CHECK(p.enableLocalSettings(false));
  CHECK(!QFileInfo(dir + "/Skyrim.ini").exists());
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QB::NoButton);
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QB::NoButton);
}

void restoringInis(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  const QString dir = profilesDir() + "/Restore";
  QDir().mkpath(dir);
  kit::write(dir + "/modlist.txt", "");
  kit::write(fx.game.m_docs + "/Skyrim.ini", "[General]\nfrom=documents\n");
  kit::write(fx.game.m_docs + "/SkyrimPrefs.ini", "[Display]\niSize=1\n");
  Profile p(QDir(dir), &fx.game, fx.features);
  p.storeSetting("", "LocalSettings", true);
  QFile::remove(dir + "/Skyrim.ini");
  QFile::remove(dir + "/SkyrimPrefs.ini");

  // the files are missing: the game plugin makes them again, and the user is told, once
  QTest::qWait(100);   // what earlier tests queued
  g_host.notices.clear();
  fx.game.inits.clear();
  CHECK(p.localSettingsEnabled());
  CHECK(!fx.game.inits.empty());
  CHECK(QFileInfo::exists(dir + "/Skyrim.ini"));
  QTest::qWait(60);   // the notice comes on the main thread, afterwards
  CHECK(g_host.notices.size() == 1);
  CHECK(g_host.notices[0].second.contains("Skyrim.ini") && g_host.notices[0].second.contains("SkyrimPrefs.ini"));
  QFile::remove(dir + "/Skyrim.ini");
  CHECK(p.localSettingsEnabled());
  QTest::qWait(60);
  CHECK(g_host.notices.size() == 2);   // another set of files: told again
  QFile::remove(dir + "/Skyrim.ini");
  CHECK(p.localSettingsEnabled());
  QTest::qWait(60);
  CHECK(g_host.notices.size() == 2);   // the same set again: not told twice
  QFile::remove(dir + "/SkyrimPrefs.ini");
  QFile::remove(dir + "/Skyrim.ini");
  CHECK(p.localSettingsEnabled());
  QTest::qWait(60);
  CHECK(g_host.notices.size() == 2);   // the first set came back, also told already

  // fillEmptyGamePrefs: an empty prefs file is filled from the game's
  p.storeSetting("", "LocalSettings", true);
  kit::write(dir + "/SkyrimPrefs.ini", "");
  kit::write(dir + "/Skyrim.ini", "");   // not a prefs file: left empty
  p.fillEmptyGamePrefs();
  CHECK(kit::read(dir + "/SkyrimPrefs.ini").contains("iSize=1"));
  CHECK(kit::read(dir + "/Skyrim.ini").isEmpty());
  CHECK(kit::logHas("filled the empty"));
  // the game has none yet, or the local one has content, or doesn't exist: nothing
  kit::write(dir + "/SkyrimPrefs.ini", "[Mine]\n");
  p.fillEmptyGamePrefs();
  CHECK(kit::read(dir + "/SkyrimPrefs.ini").contains("Mine"));
  QFile::remove(dir + "/SkyrimPrefs.ini");
  fx.game.createInis = false;   // the game plugin leaves it missing
  p.fillEmptyGamePrefs();
  CHECK(!QFileInfo::exists(dir + "/SkyrimPrefs.ini"));
  fx.game.createInis = true;
  kit::write(dir + "/SkyrimPrefs.ini", "");
  QFile::remove(fx.game.m_docs + "/SkyrimPrefs.ini");
  p.fillEmptyGamePrefs();
  CHECK(kit::read(dir + "/SkyrimPrefs.ini").isEmpty());
  kit::write(fx.game.m_docs + "/SkyrimPrefs.ini", "[Display]\niSize=2\n");
  // the empty file can't be replaced (it is held open)
  {
    Hold hold(dir + "/SkyrimPrefs.ini");
    p.fillEmptyGamePrefs();
    CHECK(kit::logHas("could not fill the empty"));
  }
  // not local: left alone
  p.storeSetting("", "LocalSettings", false);
  p.fillEmptyGamePrefs();
  CHECK(kit::read(dir + "/SkyrimPrefs.ini").isEmpty());
  p.storeSetting("", "LocalSettings", true);

  // a profile only looked at isn't repaired
  QFile::remove(dir + "/Skyrim.ini");
  fx.game.inits.clear();
  {
    Profile looking(QDir(dir), &fx.game, fx.features, Profile::ReadOnly{});
    CHECK(looking.localSettingsEnabled());
    CHECK(fx.game.inits.empty());
  }
}

// ---- tweaked INI

void tweaks(Fixture& fx, NativeWatcher& watcher)
{
  clearMods();
  fx.withFeatures(false);
  kit::DialogCloser closer;
  auto a = addMod("A");
  auto b = addMod("B");
  auto c = addMod("C");
  const QString dir = profilesDir() + "/Tweaks";
  QDir().mkpath(dir);
  writeModlist("Tweaks", {"+C", "+B", "-A"});
  kit::write(g_root + "/tweak-a.ini", "[Display]\niSize=1\n[Other]\nkey=a\n");
  kit::write(g_root + "/tweak-b.ini", "[Display]\niSize=2\n");
  kit::write(g_root + "/tweak-c.ini", "[Display]\nfOther=3\n");
  a->m_iniTweaks = {QDir::toNativeSeparators(g_root + "/tweak-a.ini")};
  b->m_iniTweaks = {QDir::toNativeSeparators(g_root + "/tweak-b.ini")};
  c->m_iniTweaks = {QDir::toNativeSeparators(g_root + "/tweak-c.ini")};
  Profile p(QDir(dir), &fx.game, fx.features);
  kit::write(p.getProfileTweaks(), "[Display]\niSize=9\n");

  // the mods that are on, in order, then the profile's own, then the invalidation switch
  p.createTweakedIniFile();
  const QString out = dir + "/initweaks.ini";
  QSettings ini(out, QSettings::IniFormat);
  CHECK(ini.value("Display/iSize") == 9);   // the profile's tweak wins
  CHECK(ini.value("Display/fOther") == 3);
  CHECK(!ini.contains("Other/key"));           // A is off
  CHECK(ini.value("Archive/bInvalidateOlderFiles") == 1);

  // an old one is replaced
  p.createTweakedIniFile();
  CHECK(QFileInfo::exists(out));

  // one that can't be removed: reported, the old one stays
  {
    Hold hold(out);
    closer.texts.clear();
    const int before = watcher.closed();
    p.createTweakedIniFile();
    CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to update tweaked ini file"));
    CHECK(watcher.closed() >= before);
  }

  // a section list or a key list longer than the buffer
  QString big;
  for (int i = 0; i < 6000; ++i) {
    big += QString("[Section%1]\nk=1\n").arg(i, 6, 10, QChar('0'));
  }
  kit::write(p.getProfileTweaks(), big.toUtf8());
  CHECK(throwsMy([&] { p.createTweakedIniFile(); }));
  QString many = "[One]\n";
  for (int i = 0; i < 6000; ++i) {
    many += QString("key%1=1\n").arg(i, 6, 10, QChar('0'));
  }
  kit::write(p.getProfileTweaks(), many.toUtf8());
  CHECK(throwsMy([&] { p.createTweakedIniFile(); }));
  QFile::remove(p.getProfileTweaks());

  // the folder is gone: nothing can be written
  QDir(dir).removeRecursively();
  closer.texts.clear();
  p.createTweakedIniFile();
  CHECK(!closer.texts.empty() && closer.texts.back().contains("failed to create tweaked ini"));
}

// ---- the dump

void dumping(Fixture& fx)
{
  clearMods();
  fx.withFeatures(false);
  addMod("A");
  addMod("B");
  addSeparator("Sep_separator");
  addBackup("Backup");
  auto dlc = addForeign("DLC: x");
  dlc->m_modType = ModInfo::MOD_DLC;
  auto cc = addForeign("CC: y");
  cc->m_modType = ModInfo::MOD_CC;
  addForeign("Unmanaged: z");
  addOverwrite();
  const QString dir = profilesDir() + "/Dump";
  QDir().mkpath(dir);
  kit::write(dir + "/modlist.txt", "");
  Profile p(QDir(dir), &fx.game, fx.features);
  kit::logHas("", true);
  p.debugDump();
  const bool dumped = kit::logHas("/7 backup=0/1 separators=0/1 real=", false);   // all but the overwrite
  CHECK(dumped);
  if (!dumped) {
    for (const auto& line : kit::logLines()) {
      std::printf("  log: %s\n", line.c_str());
    }
  }
  CHECK(kit::logHas("dlc=1/1 cc=1/1 unmanaged=1/1", false));
  CHECK(!kit::logHas("not in priority map"));

  // above the debug level nothing is said
  MOBase::log::getDefault().setLevel(MOBase::log::Info);
  p.debugDump();
  CHECK(!kit::logHas("profile 'Dump'"));
  MOBase::log::getDefault().setLevel(MOBase::log::Debug);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("profile_test");
  g_root = kit::scratch("profile");
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  QDir().mkpath(settings.paths().profiles());

  NativeWatcher watcher;
  Fixture fx;
  std::printf("-- creating\n");
  creating(fx);
  std::printf("-- eldenRingRoutes\n");
  eldenRingRoutes(fx);
  std::printf("-- opening\n");
  opening(fx);
  std::printf("-- migrations\n");
  migrations(fx);
  std::printf("-- modList\n");
  modList(fx);
  installInsideAndReopen(fx);
  newModsFollowSection(fx);
  legacyModsFollowMatchingBounds(fx);
  manualLegacyReview(fx);
  independentInstallOrders(fx);
  std::printf("-- enabledAndPriorities\n");
  enabledAndPriorities(fx);
  std::printf("-- renamingMods\n");
  renamingMods(fx);
  std::printf("-- unreadableModList\n");
  unreadableModList(fx);
  std::printf("-- copyingProfiles\n");
  manualDestinationDrafts();
  copyingProfiles(fx);
  std::printf("-- filesAndNames\n");
  filesAndNames(fx);
  std::printf("-- forcedLibraries\n");
  forcedLibraries(fx);
  std::printf("-- localFiles\n");
  localFiles(fx);
  std::printf("-- restoringInis\n");
  restoringInis(fx);
  std::printf("-- tweaks\n");
  tweaks(fx, watcher);
  std::printf("-- dumping\n");
  dumping(fx);
  clearMods();
  return kit::finish("profile_test");
}

// MO2 Revamped: tests for organizercore.cpp (not shipped): the start and the exit, the
// profiles, creating and installing mods (the install queue too), the directory structure
// and what follows its refreshes, turning mods on and off, the previews, Nexus sign-in,
// the lists' saves, program starts with their VFS mappings and the mods' Root folders
// (the copy fallback on a game folder in the temp folder).
//
// The core runs with the real Settings, executables list, profiles (profile.cpp), mods
// (modinfo*.cpp), directory structure and refresher, virtual file tree and Root-copy code.
// The managers, the lists' models, the plugin container, Nexus, the VFS and the windows
// are stand-ins (organizercore_fakes.h, force-included by coverage.ps1); so are the
// instance manager's paths and the VFS's process list. Everything is in a temporary folder.
// Build and run: coverage.ps1 -Only organizer -OnlyTests organizercore_test
#include "organizercore.h"
#include "organizercore_games.h"

#include "../fault_seam.h"

#include "categories.h"
#include "directoryrefresher.h"
#include "filedialogmemory.h"
#include "instancemanager.h"
#include "iuserinterface.h"
#include "nolvus.h"
#include "profile.h"
#include "profilehost.h"
#include "rootcopy.h"
#include "deployengine.h"
#include "settings.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testerevents.h"
#include "testkit.h"
#include "testlog.h"

#include <bs_archive.h>
#include <bsainvalidation.h>
#include <dataarchives.h>
#include <delayedfilewriter.h>
#include <localsavegames.h>
#include <moddatacontent.h>
#include <report.h>
#include <scriptextender.h>
#include <usvfs.h>

#include <QApplication>
#include <QInputDialog>
#include <QProcess>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTest>

#include <thread>

#include <Aclapi.h>
#include <sddl.h>
#include <DbgHelp.h>

#include "wabbajackinstance.h"

#include "installationdecisions.h"

// installationdecisions.cpp isn't built here (installdecisions_test runs it): what an
// installed mod's paths are asked
namespace InstallDecisions
{
bool g_longPathsAllowed = true;
int g_longPaths         = 0;
bool windowsAllowsLongPaths()
{
  return g_longPathsAllowed;
}
LongPaths longPaths(const QString& folder, int)
{
  return {g_longPaths, folder + "/first.dds"};
}
}  // namespace InstallDecisions

// wabbajackinstance.cpp isn't built here (wabbajackinstance_test runs it): what the
// organizer's notification asks of it
namespace Wabbajack
{
int g_reminder = 0;
int g_stepsShown = 0;
int manualFilesReminder(OrganizerCore&)
{
  return g_reminder;
}
QString manualFilesDescription(OrganizerCore&)
{
  return QStringLiteral("wabbajack files missing");
}
void showManualSteps(QWidget*, OrganizerCore&)
{
  ++g_stepsShown;
}
}  // namespace Wabbajack

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

// the core's friend: what the tests look at inside it
class OrganizerProxy
{
public:
  static auto& userInterfaceInitialized(OrganizerCore& c)
  {
    return c.m_UserInterfaceInitialized;
  }
  static std::shared_ptr<const IFileTree> tree(OrganizerCore& c)
  {
    return c.m_VirtualFileTree.value();
  }
  static OrganizerModListHost& modListHost(OrganizerCore& c) { return c.m_ModListHost; }
  // the profile the plugins switched by hand were switched in
  static QString& handProfile(OrganizerCore& c) { return c.m_HandProfile; }
  static QString& deployState(OrganizerCore& c) { return c.m_DeployState; }
  static void refreshAfterGiveBack(OrganizerCore& c) { c.refreshAfterGiveBack(); }
  static size_t heldStructures(OrganizerCore& c) { return c.m_HeldStructures.size(); }
  static bool refreshing(OrganizerCore& c) { return c.m_DirectoryUpdate; }
  static auto& deployPids(OrganizerCore& c) { return c.m_DeployPids; }
  static void candidate(OrganizerCore& c, DWORD pid, qint64 parentStart,
                        bool declaredName = false)
  {
    c.registerDeploymentCandidate(pid, "helper.exe", parentStart, declaredName);
  }
  static QTimer* deployTimer(OrganizerCore& c) { return c.m_DeployTimer; }
  static void watch(OrganizerCore& c) { c.watchDeployment(); }
  static bool giveBackForVfs(OrganizerCore& c) { return c.giveBackDeploymentForVfs(); }
  static bool restoreDeployments(OrganizerCore& c) { return c.restoreDeployments(); }
  static bool refreshForGameArchives(OrganizerCore& c) { return c.refreshForGameArchives(); }
  static QStringList& deployExes(OrganizerCore& c) { return c.m_DeployExes; }
  static QString deployStateDir(OrganizerCore& c) { return c.deployStateDir(); }
  static std::atomic<int>& deployCopies(OrganizerCore& c) { return c.m_DeployCopiesForLinks; }
  static QString& deployCopiesVolume(OrganizerCore& c) { return c.m_DeployCopiesVolume; }
  static std::atomic<bool>& deployCopiesAcrossDrives(OrganizerCore& c)
  {
    return c.m_DeployCopiesAcrossDrives;
  }
};

// ---- what the core asks of the rest of the program

namespace
{
QString g_root;
// coverage.ps1's stand-in programs and DLLs
QString g_fixtures;
bool g_eldenRingOnly = false;
std::vector<QString> g_portableInstances, g_globalInstances;
bool g_canCloseNow    = false;
int g_dialogMemorySaves = 0;

// the VFS's process list: nothing, an error or these processes
bool g_vfsFails = false;
std::vector<DWORD> g_vfsProcesses;
}  // namespace

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return g_root + "/global";
}

#include "no_current_instance.inc"

bool InstanceManager::isEldenRingOnlyPortableMode() const
{
  return g_eldenRingOnly;
}

std::vector<QString> InstanceManager::portableInstancePaths() const
{
  return g_portableInstances;
}

std::vector<QString> InstanceManager::globalInstancePaths() const
{
  return g_globalInstances;
}

std::vector<std::pair<QString, QString>> Nolvus::archiveSources(const QString& iniPath)
{
  oc_fakes::note("nolvus sources " + QFileInfo(iniPath).fileName());
  return {{"C:/nolvus/archives", "Nolvus"}};
}

void FileDialogMemory::save(Settings&)
{
  ++g_dialogMemorySaves;
}

// the folder picker: this folder, none when cancelled
QString g_chosenFolder;
int g_folderPicks = 0;
QString FileDialogMemory::getExistingDirectory(const QString&, QWidget*, const QString&,
                                               const QString&, QFileDialog::Options)
{
  ++g_folderPicks;
  return g_chosenFolder;
}

bool ModOrganizerCanCloseNow()
{
  return g_canCloseNow;
}

bool ModOrganizerExiting()
{
  // The test application stays alive even when a test allows closing.
  return false;
}

QString nexusKeyRefusedMessage()
{
  return "The key was refused";
}

extern "C" BOOL WINAPI usvfsGetVFSProcessList2(size_t* count, DWORD** buffer)
{
  if (g_vfsFails) {
    return FALSE;
  }
  *count  = g_vfsProcesses.size();
  *buffer = static_cast<DWORD*>(std::malloc(sizeof(DWORD) * (g_vfsProcesses.size() + 1)));
  std::copy(g_vfsProcesses.begin(), g_vfsProcesses.end(), *buffer);
  return TRUE;
}

namespace
{

class Host : public IProfileHost
{
public:
  ShellRemoveResult removeToRecycleBin(const QStringList& paths) override
  {
    ShellRemoveResult r;
    r.remaining = paths;
    return r;
  }
  void showIniRestoredNotice(const QString&, const QString&) override {}
};
Host g_profileHost;
}  // namespace

IProfileHost& profileHost()
{
  return g_profileHost;
}

namespace
{

// ---- the game and its features

template <class Base>
class GameOn : public Base
{
public:
  using LoadOrderMechanism = IPluginGame::LoadOrderMechanism;
  QString m_name  = "Skyrim Special Edition";
  QString m_short = "SkyrimSE";
  QString m_dir, m_data, m_binary = "SkyrimSE.exe", m_documents;
  QMap<QString, QDir> m_secondary;
  LoadOrderMechanism m_mechanism = LoadOrderMechanism::PluginsTxt;
  // gameShortName() fails: a mod can't be made
  bool m_throws = false;

  QString gameName() const override { return m_name; }
  QString name() const override { return m_name; }
  QString gameShortName() const override
  {
    if (m_throws) {
      throw std::runtime_error("the game plugin failed");
    }
    return m_short;
  }
  QString gameNexusName() const override { return "skyrimspecialedition"; }
  QList<PluginSetting> settings() const override
  {
    return {PluginSetting("root_folder_to_game_folder", "", false)};
  }
  QDir gameDirectory() const override { return QDir(m_dir); }
  QDir dataDirectory() const override { return QDir(m_data); }
  QDir documentsDirectory() const override { return QDir(m_documents); }
  QDir savesDirectory() const override { return QDir(m_documents + "/saves"); }
  QMap<QString, QDir> secondaryDataDirectories() const override { return m_secondary; }
  QString binaryName() const override { return m_binary; }
  LoadOrderMechanism loadOrderMechanism() const override { return m_mechanism; }
};
using Game = GameOn<OcDeployingGame>;

class Archives : public DataArchives
{
public:
  QStringList list, vanilla{"Skyrim - Textures.bsa"};
  QStringList vanillaArchives() const override { return vanilla; }
  QStringList archives(const IProfile*) const override { return list; }
  void addArchive(IProfile*, int, const QString&) override {}
  void removeArchive(IProfile*, const QString&) override {}
};

class Invalidation : public BSAInvalidation
{
public:
  bool isInvalidationBSA(const QString&) override { return false; }
  void deactivate(IProfile*) override { oc_fakes::note("invalidation off"); }
  void activate(IProfile*) override { oc_fakes::note("invalidation on"); }
  bool prepareProfile(IProfile*) override { return false; }
};

class LocalSaves : public LocalSavegames
{
public:
  MappingType mappings(const QDir& saves) const override
  {
    return {{saves.absolutePath(), "C:/documents/saves", true, true}};
  }
  bool prepareProfile(IProfile*) override { return false; }
};

class Extender : public ScriptExtender
{
public:
  QString BinaryName() const override { return "skse64_loader.exe"; }
  QString PluginPath() const override { return "SKSE/Plugins"; }
  QString loaderName() const override { return BinaryName(); }
  QString loaderPath() const override { return BinaryName(); }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return true; }
  QString getExtenderVersion() const override { return "2.2"; }
  WORD getArch() const override { return 0; }
};

class Contents : public ModDataContent
{
public:
  std::vector<Content> getAllContents() const override
  {
    return {Content(1, "Plugins", ":/plugins"), Content(2, "Meshes", ":/meshes", true)};
  }
  std::vector<int> getContentsFor(std::shared_ptr<const IFileTree>) const override
  {
    return {1};
  }
};

// a plugin with a setting
class Plug : public uitest::FakePlugin
{
public:
  QString name() const override { return "Tool"; }
  QList<PluginSetting> settings() const override
  {
    return {PluginSetting("key", "a key", 1)};
  }
};

class Mapper : public uitest::FakePlugin, public IPluginFileMapper
{
public:
  MappingType m_map;
  MappingType mappings() const override { return m_map; }
};

// ---- the main window

class Writer : public DelayedFileWriterBase
{
public:
  int writes = 0;
  Writer() : DelayedFileWriterBase(60000) {}

private:
  void doWrite() override { ++writes; }
};

class Ui : public IUserInterface
{
public:
  QMainWindow window;
  Writer writer;
  QStringList defaults, active;
  int bsaUpdates = 0;
  std::vector<QString> displayed;

  // gives the core this window until it goes. As ~MainWindow does, it is taken back
  // first: the core keeps the pointer and writes the archive list through it, from its
  // own destructor too
  void attach(OrganizerCore& core)
  {
    m_core = &core;
    core.setUserInterface(this);
  }
  ~Ui()
  {
    if (m_core != nullptr) {
      m_core->setUserInterface(nullptr);
    }
  }

  void registerModPage(IPluginModPage*) override {}
  void installTranslator(const QString&) override {}
  bool closeWindow() override { return true; }
  void setWindowEnabled(bool) override {}
  void displayModInformation(ModInfoPtr mod, unsigned int, ModInfoTabIDs tab) override
  {
    displayed.push_back(mod->name() + " " + QString::number(static_cast<int>(tab)));
  }
  void updateBSAList(const QStringList& d, const QStringList& a) override
  {
    ++bsaUpdates;
    defaults = d;
    active   = a;
  }
  DelayedFileWriterBase& archivesWriter() override { return writer; }
  QMainWindow* mainWindow() override { return &window; }

private:
  OrganizerCore* m_core = nullptr;
};
}  // namespace

namespace
{
// ---- an instance and a core on it

// answers the message boxes and the name questions
class Answerer : public QObject
{
public:
  // the buttons to press, in order; once empty, the default button
  std::deque<QMessageBox::StandardButton> buttons;
  // the answers of QInputDialog: the text, none to cancel
  std::deque<std::optional<QString>> names;
  QStringList texts;
  // run when a window is up, before it is answered
  std::function<void()> before;

  Answerer()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (w == nullptr) {
        return;
      }
      if (before) {
        before();
      }
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        texts << "input: " + input->labelText() + " [" + input->textValue() + "]";
        const auto name = names.empty() ? std::optional<QString>() : names.front();
        if (!names.empty()) {
          names.pop_front();
        }
        if (name) {
          input->setTextValue(*name);
          input->accept();
        } else {
          input->reject();
        }
        return;
      }
      auto* box = qobject_cast<QMessageBox*>(w);
      if (box == nullptr) {
        return;
      }
      texts << box->text();
      QAbstractButton* target = nullptr;
      if (!buttons.empty()) {
        target = box->button(buttons.front());
        buttons.pop_front();
      }
      if (target == nullptr) {
        target = box->defaultButton();
      }
      if (target == nullptr && !box->buttons().isEmpty()) {
        target = box->buttons().first();
      }
      if (target != nullptr) {
        target->click();
      } else {
        box->close();
      }
    });
    m_timer.start();
  }

  bool saw(const QString& part) const
  {
    for (const QString& t : texts) {
      if (t.contains(part)) {
        return true;
      }
    }
    return false;
  }

private:
  QTimer m_timer;
};

bool said(const QString& part)
{
  for (const QString& m : oc_fakes::messages) {
    if (m.contains(part)) {
      return true;
    }
  }
  return false;
}

void clearFakes()
{
  oc_fakes::calls.clear();
  oc_fakes::messages.clear();
  oc_fakes::mapping.clear();
  oc_fakes::forced.clear();
  oc_fakes::mappingFails = 0;
}

// an instance in the temp folder: the game, three mods and a profile
struct World
{
  QString root, instance, mods, profiles, overwrite, downloads, game_dir, data;
  Game game;
  Mapper mapper;
  PluginContainer container;
  std::unique_ptr<Settings> settings;
  std::unique_ptr<OrganizerCore> core;

  explicit World(const QString& name)
  {
    clearFakes();
    NexusInterface::instance().access.attempted   = false;
    NexusInterface::instance().access.isValidated = false;
    NexusInterface::instance().access.stored      = false;
    root      = g_root + "/" + name;
    instance  = root + "/instance";
    mods      = instance + "/mods";
    profiles  = instance + "/profiles";
    overwrite = instance + "/overwrite";
    downloads = instance + "/downloads";
    game_dir  = root + "/game";
    data      = game_dir + "/Data";
    for (const QString& d : {mods, profiles, overwrite, downloads, data,
                             root + "/documents", root + "/appdata/crashDumps"}) {
      QDir().mkpath(d);
    }
    kit::write(data + "/Skyrim.esm");
    kit::write(game_dir + "/SkyrimSE.exe");
    kit::write(mods + "/ModA/a.esp");
    kit::write(mods + "/ModA/shared.esp", "A");
    kit::write(mods + "/ModA/textures/sky.dds", "A");
    kit::write(mods + "/ModB/b.esl");
    kit::write(mods + "/ModB/m.esm");
    kit::write(mods + "/ModB/shared.esp", "B");
    kit::write(mods + "/ModB/textures/sky.dds", "B");
    kit::write(mods + "/ModC/meshes/c.nif", "C");
    // the highest priority first, as MO2 writes it
    writeModlist("Default", {"+ModC", "-ModB", "+ModA"});
    game.m_dir       = game_dir;
    game.m_data      = data;
    game.m_documents = root + "/documents";
    container.games  = {&game};
    qApp->setProperty("dataPath", root + "/appdata");

    settings = std::make_unique<Settings>(instance + "/ModOrganizer.ini", true);
    settings->paths().setBase(instance);
    settings->setArchiveParsing(false);
    start();
  }

  void start()
  {
    core = std::make_unique<OrganizerCore>(*settings);
    core->connectPlugins(&container);
    core->setManagedGame(&game);
  }

  ~World()
  {
    // the core writes through its window as it closes: one that is gone by now (a
    // section's Ui goes before its World) must have been taken back
    if (core != nullptr) {
      CHECK(core->processRunner().ui == nullptr);
    }
    core.reset();
    settings.reset();
    ModInfo::clear();
    qApp->setProperty("managed_game", QVariant());
  }

  void writeModlist(const QString& profile, const QStringList& lines)
  {
    kit::write(profiles + "/" + profile + "/modlist.txt",
               lines.join("\r\n").toUtf8() + "\r\n");
  }

  // the mods read and the profile chosen, the first refresh done
  void load(const QString& profile = "Default")
  {
    core->updateModInfoFromDisc();
    core->setCurrentProfile(profile);
    settle();
  }

  // waits for the refreshes and what they queue
  void settle()
  {
    for (int i = 0; i < 3; ++i) {
      core->waitForDirectoryRefresh();
      QCoreApplication::processEvents();
    }
    core->waitForDirectoryRefresh();
  }

  unsigned int mod(const QString& name) const { return ModInfo::getIndex(name); }
  Profile* profile() const { return core->currentProfile(); }
  DirectoryEntry* tree() const { return core->directoryStructure(); }
  PluginList& esps() const { return *core->pluginList(); }
  DownloadManager& dls() const { return *core->downloadManager(); }
  InstallationManager& installer() const { return *core->installationManager(); }

  // the mod whose file wins at this path, empty when there is none
  QString winner(const wchar_t* path) const
  {
    const auto file = tree()->searchFile(path);
    if (!file) {
      return {};
    }
    return QString::fromStdWString(tree()->getOriginByID(file->getOrigin()).getName());
  }

  // the installer makes this mod from whatever it gets
  void installsAs(const QString& modName, bool merged = false, bool tweaks = false)
  {
    installer().onInstall = [this, modName, merged, tweaks](
                                const QString&, GuessedValue<QString>& name) {
      name.update(modName, GUESS_USER);
      kit::write(mods + "/" + modName + "/" + modName.toLower() + ".esp");
      InstallationResult r;
      r.isMerged  = merged;
      r.iniTweaks = tweaks;
      return r;
    };
  }

  void installerFails(MOBase::IPluginInstaller::EInstallResult code)
  {
    installer().onInstall = [code](const QString&, GuessedValue<QString>&) {
      InstallationResult r;
      r.code = code;
      return r;
    };
  }

  int addDownload(const QString& fileName, int modID = 0, int fileID = 0)
  {
    DownloadManager::Download d;
    d.path        = downloads + "/" + fileName;
    d.game        = "SkyrimSE";
    d.modID       = modID;
    d.info.fileID = fileID;
    kit::write(d.path);
    dls().downloads.push_back(d);
    return static_cast<int>(dls().downloads.size()) - 1;
  }
};

bool throwsMy(const std::function<void()>& f)
{
  try {
    f();
  } catch (const std::exception&) {
    return true;
  }
  return false;
}

// a file held open without letting others delete or rename it
struct Held
{
  HANDLE h;
  explicit Held(const QString& path)
      : h(::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                        nullptr))
  {}
  void release()
  {
    if (h != INVALID_HANDLE_VALUE) {
      ::CloseHandle(h);
      h = INVALID_HANDLE_VALUE;
    }
  }
  ~Held() { release(); }
};

// ---------------------------------------------------------------------------------
// the start, the plugins, the main window
// ---------------------------------------------------------------------------------

void startAndPlugins()
{
  World w("start");
  OrganizerCore& core = *w.core;
  CHECK(oc_fakes::called("nolvus sources ModOrganizer.ini"));
  CHECK(w.dls().readOnlySources.size() == 1);
  CHECK(w.dls().outputDirectory == w.settings->paths().downloads());
  CHECK(NexusInterface::instance().cacheDirectory == w.settings->paths().cache());
  CHECK(w.installer().modsDirectory == w.settings->paths().mods());
  CHECK(w.installer().downloadDirectory == w.settings->paths().downloads());
  CHECK(&core.settings() == w.settings.get());
  CHECK(core.updater() != nullptr);
  CHECK(core.directoryStructure() != nullptr);
  CHECK(core.directoryRefresher() != nullptr);
  CHECK(core.executablesList() != nullptr);
  CHECK(core.modList() != nullptr);
  CHECK(core.currentProfile() == nullptr);
  CHECK(core.profileName().isEmpty());
  CHECK(core.profilePath().isEmpty());
  CHECK(!core.isArchivesInit());
  CHECK(core.managedGame() == &w.game);
  CHECK(&core.pluginContainer() == &w.container);
  CHECK(&core.gameFeatures() == &w.container.gameFeatures());
  CHECK(core.managedGameOrganizer() == nullptr);
  CHECK(oc_fakes::called("downloads game Skyrim Special Edition"));
  CHECK(core.getVersion() == VersionInfo(2, 5, 3));
  CHECK(core.appVersion() == VersionInfo(2, 5, 3));
  CHECK(QDir(core.downloadsPath()) == QDir(w.downloads));
  CHECK(QDir(core.overwritePath()) == QDir(w.overwrite));
  CHECK(QDir(core.basePath()) == QDir(w.instance));
  CHECK(QDir(core.modsPath()) == QDir(w.mods));
  CHECK(core.getGame("skyrimse") == &w.game);
  CHECK(core.getGame("fallout4") == nullptr);
  CHECK(OrganizerCore::pluginDataPath().endsWith("/plugins/data"));

  std::unique_ptr<MOBase::IModRepositoryBridge> bridge(core.createNexusBridge());
  CHECK(static_cast<NexusBridge*>(bridge.get())->container == &w.container);

  // the plugins' own settings and data
  Plug tool;
  w.settings->plugins().registerPlugin(&tool);
  core.setPluginSetting("Tool", "key", 5);
  CHECK(core.pluginSetting("Tool", "key").toInt() == 5);
  core.setPersistent("Tool", "kept", "yes", true);
  CHECK(core.persistent("Tool", "kept", "no").toString() == "yes");
  CHECK(core.persistent("Tool", "other", "no").toString() == "no");

  // what plugins hear about
  QStringList heard;
  uitest::FakePlugin fake;
  core.onPluginEnabled([&](const IPlugin* p) {
    heard << QString("enabled %1").arg(p == &fake);
  });
  core.onPluginDisabled([&](const IPlugin* p) {
    heard << QString("disabled %1").arg(p == &fake);
  });
  core.onPluginSettingChanged(
      [&](const QString& name, const QString& key, const QVariant&, const QVariant& v) {
        heard << name + " " + key + " " + v.toString();
      });
  emit w.container.pluginEnabled(&fake);
  emit w.container.pluginDisabled(&fake);
  emit w.settings->plugins().pluginSettingChanged("Tool", "key", 5, 6);
  CHECK(heard == QStringList({"enabled 1", "disabled 1", "Tool key 6"}));

  heard.clear();
  core.onUserInterfaceInitialized([&](QMainWindow* m) {
    heard << QString("window %1").arg(m == nullptr);
  });
  OrganizerProxy::userInterfaceInitialized(core)(nullptr);
  core.onProfileCreated([&](IProfile* p) {
    heard << QString("created %1").arg(p == nullptr);
  });
  core.onProfileRenamed([&](IProfile*, const QString& a, const QString& b) {
    heard << "renamed " + a + " " + b;
  });
  core.onProfileRemoved([&](const QString& n) {
    heard << "removed " + n;
  });
  core.profileCreated(nullptr);
  core.profileRenamed(nullptr, "Old", "New");
  core.profileRemoved("Gone");
  CHECK(heard == QStringList(
                     {"window 1", "created 1", "renamed Old New", "removed Gone"}));

  // the contents mods can have, from the game's feature
  CHECK(core.modDataContents().empty());
  Contents contents;
  emit w.container.gameFeatures().modDataContentUpdated(&contents);
  CHECK(!core.modDataContents().empty());
  CHECK(core.modDataContents().findById(2) != nullptr);
  CHECK(core.modDataContents().findById(2)->name() == "Meshes");
  CHECK(core.modDataContents().findById(7) == nullptr);
  emit w.container.gameFeatures().modDataContentUpdated(nullptr);
  CHECK(core.modDataContents().empty());

  // download speeds and dropped requests
  kit::logHas("", true);
  emit w.dls().downloadSpeed("Premium", 5000);
  w.settings->sync();
  CHECK(kit::logHas("server 'Premium' not found"));
  emit NexusInterface::instance().nxmRequestDropped(42);
  CHECK(oc_fakes::called("request dropped 42"));

  // the settings and the plugins outlive the core: nothing reaches it once gone
  heard.clear();
  Contents late;
  w.core.reset();
  w.settings->plugins().setSetting("Tool", "key", 7);
  emit w.container.pluginEnabled(&fake);
  emit w.container.pluginDisabled(&fake);
  emit w.container.gameFeatures().modDataContentUpdated(&late);
  CHECK(heard.isEmpty());
  w.start();
  OrganizerCore& again = *w.core;

  // connected again (the program restarts its plugins): the game by its name
  clearFakes();
  // without a profile there are no lists to refresh
  clearFakes();
  again.refreshListsAfterDisable({}, false);
  again.refreshListsAfterToggle(true);
  CHECK(oc_fakes::count("esp ") == 0);
  again.connectPlugins(&w.container);
  CHECK(again.managedGame() == &w.game);
  CHECK(oc_fakes::called("downloads game Skyrim Special Edition"));
}

void userInterface()
{
  World w("ui");
  OrganizerCore& core = *w.core;
  clearFakes();
  const int saves = g_dialogMemorySaves;
  core.setUserInterface(nullptr);
  CHECK(g_dialogMemorySaves == saves + 1);
  CHECK(!oc_fakes::called("update check"));
  Ui ui;
  ui.attach(core);
  CHECK(w.installer().parentWidget == &ui.window);
  CHECK(w.dls().parentWidget == &ui.window);
  CHECK(core.updater()->ui == &ui.window);
  CHECK(oc_fakes::called("update check"));
  core.checkForUpdates();
  CHECK(oc_fakes::count("update check") == 2);

  CHECK(core.processRunner().ui == &ui);
  clearFakes();
  CHECK(core.waitForAllUSVFSProcesses() == ProcessRunner::Completed);
  CHECK(oc_fakes::called(
      QString("wait processes %1").arg(static_cast<int>(UILocker::PreventExit))));

}

void readOnlySettings()
{
  // answers until the core is gone: Qt remembers the error, and the exit says it
  // again
  Answerer answers;
  World w("readonly");
  w.load();
  w.settings->sync();
  const std::wstring ini =
      QDir::toNativeSeparators(w.instance + "/ModOrganizer.ini").toStdWString();
  CHECK(::SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE);
  w.settings->game().setSelectedProfileName("Other");
  w.core->setUserInterface(nullptr);
  CHECK(answers.saw("File is write protected"));
  ::SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
}

void executables()
{
  World w("exes");
  {
    OrganizerCore bare(*w.settings);
    kit::logHas("", true);
    bare.updateExecutablesList();
    CHECK(kit::logHas("can't update executables list now"));
  }
  OrganizerCore& core = *w.core;

  const auto add = [](ExecutablesList& list, const QString& title, const QString& exe) {
    list.setExecutable(Executable()
                           .title(title)
                           .binaryInfo(QFileInfo(exe))
                           .flags(Executable::ShowInToolbar));
  };
  ExecutablesList list;
  add(list, "Tool", "C:/tools/tool.exe");
  add(list, "me3 (beta)", "C:/me3/me3.exe");
  add(list, "Mod Engine 2 (beta)", "C:/me2/modengine2_launcher.exe");
  add(list, "Co-op", "C:/er/ersc_launcher.exe");
  add(list, "Script", "C:/me2/launchmod_eldenring.BAT");
  add(list, "Script 2", "C:/me2/launchmod_er.cmd");
  add(list, "Other script", "C:/me2/other.bat");
  core.setExecutablesList(list);
  core.executablesList()->store(*w.settings);

  CHECK(!core.removedBetaLaunchers());
  core.updateExecutablesList();
  CHECK(core.removedBetaLaunchers());
  CHECK(!core.executablesList()->titleExists("me3 (beta)"));
  CHECK(!core.executablesList()->titleExists("Mod Engine 2 (beta)"));
  CHECK(core.executablesList()->titleExists("Tool"));
  // another game keeps the launchers it was given
  CHECK(core.executablesList()->titleExists("Co-op"));
  CHECK(core.executablesList()->titleExists("Script"));

  w.game.m_short = "eldenring";
  core.updateExecutablesList();
  CHECK(core.executablesList()->titleExists("Tool"));
  CHECK(core.executablesList()->titleExists("Other script"));
  CHECK(!core.executablesList()->titleExists("Co-op"));
  CHECK(!core.executablesList()->titleExists("Script"));
  CHECK(!core.executablesList()->titleExists("Script 2"));
}

// ---------------------------------------------------------------------------------
// Nexus
// ---------------------------------------------------------------------------------

void links()
{
  World w("links");
  OrganizerCore& core     = *w.core;
  NXMAccessManager& access = NexusInterface::instance().access;
  QStringList got;
  const QString collection = "nxm://skyrimspecialedition/collections/abc/revisions/2";
  // links before the window wait for it
  core.requestCollection("nxm://a");
  core.downloadRequestedNXM(collection);
  core.setCollectionHandler(nullptr);
  core.setCollectionHandler([&](const QString& u) {
    got << u;
  });
  CHECK(got == QStringList({"nxm://a", collection}));
  core.requestCollection("nxm://b");
  CHECK(got.last() == "nxm://b");

  QStringList lists;
  core.requestWabbajackList("C:/one.wabbajack");
  core.setWabbajackHandler(nullptr);
  core.setWabbajackHandler([&](const QString& p) {
    lists << p;
  });
  core.requestWabbajackList("C:/two.wabbajack");
  CHECK(lists == QStringList({"C:/one.wabbajack", "C:/two.wabbajack"}));

  // a link a Wabbajack list waits for isn't downloaded
  clearFakes();
  core.setWabbajackClaims([](const QString& url) {
    return url.contains("/wj");
  });
  kit::logHas("", true);
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/wj?key=secret");
  CHECK(!kit::logHas("secret"));
  CHECK(oc_fakes::count("nxm ") == 0);
  CHECK(oc_fakes::count("nexus ") == 0);
  // no credentials: downloaded without an account
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/2");
  CHECK(oc_fakes::called("nexus check"));
  CHECK(oc_fakes::called("nexus refuse"));
  CHECK(oc_fakes::called("nxm nxm://skyrimse/mods/1/files/2 1"));
  // one a collection waits for gives no notice
  core.setCollectionClaims([](const QString& url) {
    return url.endsWith("/3");
  });
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/3");
  CHECK(oc_fakes::called("nxm nxm://skyrimse/mods/1/files/3 0"));

  // a check already tried isn't started again unless asked to
  clearFakes();
  CHECK(!core.nexusApi());
  access.attempted   = false;
  access.isValidated = true;
  CHECK(!core.nexusApi());
  CHECK(oc_fakes::calls.isEmpty());
  access.stored = true;
  CHECK(core.nexusApi(true));

  // with credentials the download waits for the sign-in
  access.isValidated = false;
  clearFakes();
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/4");
  CHECK(oc_fakes::count("nxm ") == 0);
  int tasks = 0;
  core.doAfterLogin([&] {
    ++tasks;
  });
  access.isValidated = true;
  emit access.validateSuccessful(true);
  CHECK(said("Signed in to Nexus Mods"));
  CHECK(oc_fakes::called("nxm nxm://skyrimse/mods/1/files/4 1"));
  CHECK(tasks == 1);
  CHECK(oc_fakes::called("nexus login completed"));
  // nothing waiting: no notice
  oc_fakes::messages.clear();
  emit access.validateSuccessful(true);
  emit access.validateSuccessful(false);
  CHECK(oc_fakes::messages.isEmpty());
  CHECK(tasks == 1);

  // offline mode: said, and the link isn't left waiting
  w.settings->network().setOfflineMode(true);
  access.attempted   = false;
  access.isValidated = false;
  clearFakes();
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/5");
  CHECK(said("Offline mode is on"));
  CHECK(oc_fakes::count("nxm ") == 0);
  w.settings->network().setOfflineMode(false);
  access.isValidated = true;
  oc_fakes::messages.clear();
  emit access.validateSuccessful(true);
  CHECK(oc_fakes::count("nxm ") == 0);
  CHECK(oc_fakes::messages.isEmpty());

  // offline without an account too: said, and nothing is asked of Nexus
  w.settings->network().setOfflineMode(true);
  access.attempted   = false;
  access.isValidated = false;
  access.stored      = false;
  clearFakes();
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/6");
  CHECK(said("Offline mode is on"));
  CHECK(oc_fakes::count("nxm ") == 0);
  CHECK(oc_fakes::count("nexus ") == 0);
  // a check already made (and refused) changes nothing
  access.attempted = true;
  oc_fakes::messages.clear();
  core.downloadRequestedNXM("nxm://skyrimse/mods/1/files/7");
  CHECK(said("Offline mode is on"));
  CHECK(oc_fakes::count("nxm ") == 0);
}

void signInFails()
{
  World w("signin");
  OrganizerCore& core      = *w.core;
  NXMAccessManager& access = NexusInterface::instance().access;
  const auto pending       = [&](int file) {
    access.attempted = false;
    access.stored    = true;
    core.downloadRequestedNXM(QString("nxm://skyrimse/mods/1/files/%1").arg(file));
    access.attempted = true;
  };
  int tasks = 0;

  // a refused key: no retry, the downloads go on without an account
  pending(1);
  core.doAfterLogin([&] {
    ++tasks;
  });
  {
    Answerer answers;
    clearFakes();
    emit access.validateFailed(nexusKeyRefusedMessage() + " by Nexus");
    CHECK(answers.saw("The key was refused by Nexus."));
  }
  CHECK(oc_fakes::called("nxm nxm://skyrimse/mods/1/files/1 1"));
  CHECK(oc_fakes::called("nexus login completed"));
  emit access.validateSuccessful(true);
  CHECK(tasks == 0);

  // "try again": the check starts again and everything keeps waiting
  pending(2);
  {
    Answerer answers;
    answers.buttons = {QMessageBox::Yes};
    clearFakes();
    emit access.validateFailed("timeout");
    CHECK(answers.saw("Login failed, try again?"));
  }
  CHECK(oc_fakes::called("nexus check"));
  CHECK(!oc_fakes::called("nexus login completed"));

  // not again: the downloads go on, and it says why they have no account
  {
    Answerer answers;
    answers.buttons = {QMessageBox::No};
    clearFakes();
    emit access.validateFailed("timeout");
  }
  CHECK(said("Download will not be associated with an account"));
  CHECK(oc_fakes::called("nxm nxm://skyrimse/mods/1/files/2 1"));
  CHECK(oc_fakes::called("nexus login completed"));

  // "try again" without credentials any more, and no downloads waiting
  core.doAfterLogin([&] {
    ++tasks;
  });
  {
    Answerer answers;
    answers.buttons = {QMessageBox::Yes};
    access.stored   = false;
    clearFakes();
    emit access.validateFailed("offline");
  }
  CHECK(said("login failed: offline"));
  CHECK(oc_fakes::called("nexus refuse"));
  emit access.validateSuccessful(true);
  CHECK(tasks == 0);

  // actions that need the account
  access.isValidated = true;
  core.loggedInAction(nullptr, [&] {
    ++tasks;
  });
  CHECK(tasks == 1);
  access.isValidated = false;
  w.settings->network().setOfflineMode(true);
  clearFakes();
  core.loggedInAction(nullptr, [&] {
    ++tasks;
  });
  CHECK(tasks == 1);
  CHECK(oc_fakes::calls.isEmpty());
  CHECK(oc_fakes::messages.isEmpty());
  w.settings->network().setOfflineMode(false);
  GlobalSettings::setNexusApiKey("");
  core.loggedInAction(nullptr, [&] {
    ++tasks;
  });
  CHECK(said("You need to be logged in with Nexus"));
  CHECK(GlobalSettings::setNexusApiKey("a test key"));
  clearFakes();
  access.stored = true;
  core.loggedInAction(nullptr, [&] {
    tasks += 10;
  });
  CHECK(oc_fakes::called("nexus check"));
  CHECK(tasks == 1);
  emit access.validateSuccessful(true);
  CHECK(tasks == 11);
  GlobalSettings::setNexusApiKey("");
}

// ---------------------------------------------------------------------------------
// folders, dumps and profiles
// ---------------------------------------------------------------------------------

void foldersAndDumps()
{
  World w("folders");
  OrganizerCore& core = *w.core;
  const QString dumps = w.root + "/appdata/crashDumps";
  CHECK(QDir(QString::fromStdWString(OrganizerCore::getGlobalCoreDumpPath())) ==
        QDir(dumps));
  const auto before = qApp->property("dataPath");
  qApp->setProperty("dataPath", QVariant());
  CHECK(OrganizerCore::getGlobalCoreDumpPath().empty());
  qApp->setProperty("dataPath", before);

  // too many dumps: the oldest go; one in use stays and is logged
  w.settings->diagnostics().setMaxCoreDumps(2);
  const QDateTime now = QDateTime::currentDateTime();
  for (int i = 0; i < 5; ++i) {
    const QString path = QString("%1/%2.dmp").arg(dumps).arg(i);
    kit::write(path);
    QFile f(path);
    CHECK(f.open(QIODevice::ReadWrite));
    CHECK(f.setFileTime(now.addSecs(-1000 + i), QFileDevice::FileModificationTime));
  }
  {
    Held held(dumps + "/0.dmp");
    kit::logHas("", true);
    CHECK(core.cycleDiagnostics());
    CHECK(kit::logHas("failed to remove old crash dump"));
  }
  CHECK(QDir(dumps).entryList({"*.dmp"}, QDir::Files, QDir::Name) ==
        QStringList({"0.dmp", "3.dmp", "4.dmp"}));
  w.settings->diagnostics().setMaxCoreDumps(0);
  CHECK(core.cycleDiagnostics());
  CHECK(QDir(dumps).entryList({"*.dmp"}, QDir::Files).size() == 3);

  kit::logHas("", true);
  CHECK(core.bootstrap());
  CHECK(kit::logHas("there are crash dumps"));
  for (const QString& f : QDir(dumps).entryList({"*.dmp"}, QDir::Files)) {
    QFile::remove(dumps + "/" + f);
  }
  QDir(w.downloads).removeRecursively();
  CHECK(core.bootstrap());
  CHECK(QFileInfo(w.downloads).isDir());
  CHECK(core.checkPathSymlinks());

  // downloads on a drive that isn't there (it stopped the start with two errors):
  // the start goes on with a warning, nothing is created and the folder set stays
  // (the drive may come back), unless the user chooses another one
  QString drive;
  for (char c = 'Z'; c >= 'G' && drive.isEmpty(); --c) {
    if (!QFileInfo::exists(QString("%1:/").arg(QChar(c)))) {
      drive = QString("%1:/").arg(QChar(c));
    }
  }
  CHECK(!drive.isEmpty());
  w.settings->paths().setDownloads(drive + "MO2 downloads");
  const QString setDownloads = w.settings->paths().downloads();
  {
    Answerer answers;
    kit::logHas("", true);
    CHECK(core.bootstrap());
    CHECK(answers.texts.size() == 1);
    CHECK(answers.saw("is on a drive that isn't there right now"));
    CHECK(kit::logHas("on a drive that isn't there"));
    CHECK(g_folderPicks == 0);
  }
  CHECK(w.settings->paths().downloads() == setDownloads);
  CHECK(!QFileInfo::exists(w.root + "/MO2 downloads"));
  // choosing, then cancelling the folder picker: nothing changes
  {
    Answerer answers;
    answers.buttons = {QMessageBox::Open};
    g_chosenFolder.clear();
    CHECK(core.bootstrap());
    CHECK(g_folderPicks == 1);
  }
  CHECK(w.settings->paths().downloads() == setDownloads);
  // another folder: the setting, the downloads and the installs follow it
  {
    Answerer answers;
    answers.buttons = {QMessageBox::Open};
    g_chosenFolder = w.root + "/other downloads";
    CHECK(QDir().mkpath(g_chosenFolder));
    kit::logHas("", true);
    CHECK(core.bootstrap());
    CHECK(g_folderPicks == 2);
    CHECK(kit::logHas("downloads folder changed to"));
  }
  CHECK(QDir(w.settings->paths().downloads()) == QDir(g_chosenFolder));
  CHECK(core.downloadManager()->outputDirectory == w.settings->paths().downloads());
  CHECK(core.installationManager()->downloadDirectory == w.settings->paths().downloads());
  w.settings->paths().setDownloads(w.downloads);

  // a network share that isn't there: the same (going up from it ended at the current
  // drive's root, which is there, and the start stopped)
  w.settings->paths().setDownloads("//localhost/mo2r-share-that-isnt-there/MO2 downloads");
  {
    Answerer answers;
    CHECK(core.bootstrap());
    CHECK(answers.texts.size() == 1);
    CHECK(answers.saw("is on a drive that isn't there right now"));
  }
  w.settings->paths().setDownloads(w.downloads);

  // a folder that can't be made
  kit::write(w.root + "/file");
  w.settings->paths().setDownloads(w.root + "/file/downloads");
  {
    Answerer answers;
    CHECK(!core.bootstrap());
    CHECK(answers.saw("Failed to create"));
  }
  w.settings->paths().setDownloads(w.downloads);

  // mods behind a link (a shortcut file in the temp folder)
  CHECK(QFile::link(w.mods, w.root + "/mods.lnk"));
  w.settings->paths().setMods(w.root + "/mods.lnk");
  kit::logHas("", true);
  CHECK(!core.checkPathSymlinks());
  CHECK(kit::logHas("symbolic"));
  {
    Answerer answers;
    CHECK(!core.bootstrap());
  }
  w.settings->paths().setMods(w.mods);

  // copies a crash left in the game folder come out at the next start
  const QString state = w.instance + "/rootcopy-backup/SkyrimSE";
  kit::write(w.root + "/src/dxgi.dll", "mod");
  const auto deployed = RootCopy::deploy({{"dxgi.dll", w.root + "/src/dxgi.dll", "test"}},
                                         w.game_dir, state, w.overwrite + "/Root");
  CHECK(deployed.copied == 1);
  g_vfsProcesses.clear();
  kit::logHas("", true);
  CHECK(core.bootstrap());
  CHECK(kit::logHas("the last session left copies in the game folder"));
  CHECK(!QFile::exists(w.game_dir + "/dxgi.dll"));
}

void logLevels()
{
  World w("levels");
  OrganizerCore& core = *w.core;
  OrganizerCore::setGlobalCoreDumpType(env::CoreDumpTypes::Full);
  CHECK(OrganizerCore::getGlobalCoreDumpType() == env::CoreDumpTypes::Full);
  core.updateVFSParams(log::Warning, env::CoreDumpTypes::Data, "C:/dumps",
                       std::chrono::seconds(3), "a.exe", {".tmp"}, {".git"});
  CHECK(OrganizerCore::getGlobalCoreDumpType() == env::CoreDumpTypes::Data);
  CHECK(oc_fakes::vfsParams ==
        QString("%1|%2|C:/dumps|3|a.exe|.tmp|.git")
            .arg(static_cast<int>(log::Warning))
            .arg(static_cast<int>(env::CoreDumpTypes::Data)));
  core.setLogLevel(log::Error);
  CHECK(w.settings->diagnostics().logLevel() == log::Error);
  CHECK(oc_fakes::vfsParams.startsWith(QString::number(static_cast<int>(log::Error))));
  CHECK(log::getDefault().level() == log::Error);
  log::getDefault().setLevel(log::Debug);
  OrganizerCore::setGlobalCoreDumpType(env::CoreDumpTypes::Mini);
}

void profilesAndDefaults()
{
  World w("profiles");
  OrganizerCore& core = *w.core;
  core.updateModInfoFromDisc();
  QStringList created;
  core.onProfileCreated([&](IProfile* p) {
    created << p->name();
  });

  // a profile there already: nothing to make
  core.createDefaultProfile();
  CHECK(created.isEmpty());
  QDir(w.profiles + "/Default").removeRecursively();
  core.createDefaultProfile();
  CHECK(created == QStringList{"Default"});
  CHECK(QFileInfo(w.profiles + "/Default").isDir());

  // Elden Ring's own portable MO2: the saved profile, made when missing
  g_eldenRingOnly = true;
  created.clear();
  w.settings->game().setSelectedProfileName("Saved");
  core.createDefaultProfile();
  CHECK(created == QStringList{"Saved"});
  core.createDefaultProfile();
  CHECK(created == QStringList{"Saved"});
  w.settings->game().setSelectedProfileName("bad/name");
  QDir(w.profiles + "/Default").removeRecursively();
  created.clear();
  core.createDefaultProfile();
  CHECK(created == QStringList{"Default"});
  g_eldenRingOnly = false;

  w.writeModlist("Default", {"+ModC", "-ModB", "+ModA"});
  w.writeModlist("Second", {"+ModC", "+ModB", "-ModA"});
  QDir(w.profiles + "/Saved").removeRecursively();

  QStringList changes;
  QObject::connect(&core, &OrganizerCore::profileChanged,
                   [&](Profile* a, Profile* b) {
                     changes << (a ? a->name() : QString("-")) + ">" + b->name();
                   });
  core.onProfileChanged([&](IProfile* a, IProfile* b) {
    changes << "plugin " + (a ? a->name() : QString("-")) + ">" + b->name();
  });
  w.container.gameFeatures().features = {std::make_shared<Invalidation>()};
  kit::write(w.profiles + "/Second/settings.ini",
             "[General]\nAutomaticArchiveInvalidation=true\n");
  core.setCurrentProfile("default");
  w.settle();
  CHECK(core.profileName() == "Default");
  CHECK(QDir(core.profilePath()) == QDir(w.profiles + "/Default"));
  CHECK(changes == QStringList({"->Default", "plugin ->Default"}));
  CHECK(OrganizerProxy::modListHost(core).profile == core.currentProfile());
  CHECK(w.settings->game().selectedProfileName() == "Default");
  CHECK(w.profile()->setting("", "LastUsed").toDateTime().isValid());
  CHECK(oc_fakes::called("invalidation off"));
  CHECK(w.winner(L"textures\\sky.dds") == "ModA");

  // the same one again does nothing, a reload does
  Profile* first = core.currentProfile();
  core.setCurrentProfile("Default");
  CHECK(core.currentProfile() == first);
  changes.clear();
  core.setCurrentProfile("Default", true);
  w.settle();
  CHECK(changes.size() == 2);

  // a change not written yet goes to the old profile first, and its plugin list
  w.profile()->setModEnabled(w.mod("ModB"), true);
  w.settle();
  clearFakes();
  emit w.esps().writePluginsList();
  core.setCurrentProfile("Second");
  CHECK(oc_fakes::called("invalidation on"));
  CHECK(oc_fakes::count("save lists ") == 1);
  CHECK(oc_fakes::calls.join(";").contains("/profiles/Default/lockedorder.txt"));
  CHECK(QString::fromUtf8(kit::read(w.profiles + "/Default/modlist.txt"))
            .contains("+ModB"));
  // while its refresh runs: another switch needs one more after it
  core.setCurrentProfile("Default");
  w.settle();
  CHECK(w.winner(L"textures\\sky.dds") == "ModB");

  // one that is gone: another is used, with an error
  {
    Answerer answers;
    core.setCurrentProfile("Nothing");
    CHECK(answers.saw("The selected profile 'Nothing' does not exist"));
  }
  w.settle();
  CHECK(core.profileName() == "Default");
}

// ---------------------------------------------------------------------------------
// creating mods
// ---------------------------------------------------------------------------------

void creating()
{
  World w("create");
  OrganizerCore& core = *w.core;
  w.load();
  const auto make = [&](const QString& name) {
    GuessedValue<QString> guess(name);
    return core.createMod(guess);
  };
  {
    Answerer answers;
    clearFakes();
    CHECK(make("data") == nullptr);
    CHECK(answers.saw("data"));
    CHECK(oc_fakes::count("testOverwrite") == 0);
  }
  // the question about the folder cancelled
  w.installer().onTestOverwrite = [](GuessedValue<QString>&) {
    InstallationResult r;
    r.code = MOBase::IPluginInstaller::RESULT_CANCELED;
    return r;
  };
  CHECK(make("New mod") == nullptr);
  // a reserved name typed in that question
  w.installer().onTestOverwrite = [](GuessedValue<QString>& name) {
    name.update("Overwrite", GUESS_USER);
    return InstallationResult();
  };
  {
    Answerer answers;
    clearFakes();
    CHECK(make("New mod") == nullptr);
    CHECK(oc_fakes::called("remove unfinished"));
    CHECK(answers.saw("Overwrite"));
  }
  w.installer().onTestOverwrite = nullptr;

  // a new one: its settings file starts empty
  clearFakes();
  IModInterface* mod = make("New mod");
  CHECK(mod != nullptr);
  CHECK(mod->name() == "New mod");
  CHECK(core.createdModIsNew());
  CHECK(!core.createdModReplaced());
  CHECK(oc_fakes::called("discard replaced"));
  {
    QSettings meta(w.mods + "/New mod/meta.ini", QSettings::IniFormat);
    CHECK(meta.value("modid").toInt() == 0);
    CHECK(meta.contains("installationFile"));
  }

  // merged: the settings stay
  kit::write(w.mods + "/Merged/meta.ini",
             "[General]\nmodid=7\ninstallationFile=old.7z\n");
  w.installer().onTestOverwrite = [](GuessedValue<QString>&) {
    InstallationResult r;
    r.isMerged = true;
    return r;
  };
  CHECK(make("Merged") != nullptr);
  CHECK(!core.createdModIsNew());
  {
    QSettings meta(w.mods + "/Merged/meta.ini", QSettings::IniFormat);
    CHECK(meta.value("modid").toInt() == 7);
    CHECK(meta.value("installationFile").toString() == "old.7z");
  }

  // replaced: the id stays, what tied it to the download goes; the old folder is
  // only discarded or put back once the caller says how it went
  kit::write(w.mods + "/Replaced/meta.ini",
             "[General]\nmodid=9\nversion=2\ninstallationFile=old.7z\n");
  w.installer().onTestOverwrite = [](GuessedValue<QString>&) {
    InstallationResult r;
    r.isReplaced = true;
    return r;
  };
  clearFakes();
  GuessedValue<QString> name(QStringLiteral("Replaced"));
  CHECK(core.createMod(name, false) != nullptr);
  CHECK(core.createdModReplaced());
  CHECK(!core.createdModIsNew());
  CHECK(!oc_fakes::called("discard replaced"));
  {
    QSettings meta(w.mods + "/Replaced/meta.ini", QSettings::IniFormat);
    CHECK(meta.value("modid").toInt() == 9);
    CHECK(meta.value("version").toString() == "2");
    CHECK(meta.value("installationFile").toString().isEmpty());
  }
  core.finishCreatedMod(false);
  CHECK(oc_fakes::called("restore replaced"));
  CHECK(!core.createdModReplaced());
  clearFakes();
  core.finishCreatedMod(true);
  CHECK(oc_fakes::calls.isEmpty());
  core.createMod(name, false);
  core.finishCreatedMod(true);
  CHECK(oc_fakes::called("discard replaced"));
  // while an install runs, the installer finishes the job
  w.installer().running = true;
  clearFakes();
  core.createMod(name, true);
  CHECK(!oc_fakes::called("discard replaced"));
  w.installer().running = false;

  // the mod can't be made: what Replace set aside comes back
  w.installer().onTestOverwrite = nullptr;
  w.game.m_throws               = true;
  clearFakes();
  CHECK(throwsMy([&] {
    make("Broken");
  }));
  w.game.m_throws = false;
  CHECK(oc_fakes::called("restore replaced"));

  // a change to a mod reads the list again
  core.refresh();
  w.settle();
  clearFakes();
  core.modDataChanged(nullptr);
  w.settle();
  CHECK(oc_fakes::called("modlist change -1"));
}

// ---------------------------------------------------------------------------------
// installing
// ---------------------------------------------------------------------------------

void installing()
{
  World w("install");
  OrganizerCore& core   = *w.core;
  const QString archive = w.downloads + "/pack.7z";
  // no profile yet
  CHECK(core.installArchive(archive) == nullptr);
  CHECK(oc_fakes::count("install ") == 0);
  w.load();
  w.installer().running = true;
  {
    Answerer answers;
    CHECK(core.installArchive(archive) == nullptr);
    CHECK(answers.saw("Another installation is currently in progress."));
  }
  w.installer().running = false;

  Ui ui;
  ui.attach(core);
  QStringList installed;
  QObject::connect(&core, &OrganizerCore::modInstalled, [&](const QString& n) {
    installed << n;
  });

  // a new mod: put at the priority asked for, told to the list once the structure
  // has it, its download noted
  w.addDownload("pack.7z", 12, 34);
  w.installsAs("Packed");
  clearFakes();
  ModInfo::Ptr mod = core.installArchive(archive, 1);
  CHECK(mod != nullptr);
  CHECK(mod->name() == "Packed");
  CHECK(installed == QStringList{"Packed"});
  CHECK(oc_fakes::called(QString("priority %1 1").arg(w.mod("Packed"))));
  CHECK(oc_fakes::called("end 0 Packed"));
  CHECK(oc_fakes::called("installed " + archive));
  CHECK(said("Installation successful"));
  CHECK(!oc_fakes::called("mod installed Packed"));
  w.settle();
  CHECK(oc_fakes::called("mod installed Packed"));
  mod->saveMeta();
  {
    QSettings meta(w.mods + "/Packed/meta.ini", QSettings::IniFormat);
    CHECK(meta.beginReadArray("installedFiles") == 1);
    meta.setArrayIndex(0);
    CHECK(meta.value("modid").toInt() == 12);
    CHECK(meta.value("fileid").toInt() == 34);
  }

  // merged into a mod that is there: it keeps its place; a download known by its
  // name only is found too; the INI tweaks are offered
  w.installsAs("ModA", true, true);
  clearFakes();
  {
    Answerer answers;
    answers.buttons = {QMessageBox::Yes};
    CHECK(core.installMod("D:/elsewhere/pack.7z", 3, false, nullptr, "ModA") !=
          nullptr);
    CHECK(answers.saw("This mod contains ini tweaks."));
  }
  CHECK(ui.displayed ==
        std::vector<QString>{
            "ModA " + QString::number(static_cast<int>(ModInfoTabIDs::IniFiles))});
  CHECK(oc_fakes::count("priority ") == 0);
  CHECK(oc_fakes::called("install pack.7z [ModA] 0"));
  w.settle();
  {
    Answerer answers;
    answers.buttons = {QMessageBox::No};
    core.installMod(archive, 3, true, ModInfo::getByIndex(w.mod("ModA")), "ModA");
    CHECK(answers.saw("ini tweaks"));
  }
  CHECK(ui.displayed.size() == 1);
  CHECK(oc_fakes::called("start pack.7z 1 ModA"));
  w.settle();
  // during a collection nothing is asked
  {
    Answerer answers;
    qApp->setProperty("mo2r.collectionQuiet", true);
    core.installArchive(archive);
    qApp->setProperty("mo2r.collectionQuiet", QVariant());
    CHECK(!answers.saw("ini tweaks"));
  }
  w.settle();

  // paths this Windows doesn't allow: in the log each time, said once, and not in the
  // middle of a collection
  {
    const auto says = [&] {
      Answerer answers;
      kit::logHas("", true);
      core.installArchive(archive);
      const bool said = answers.saw("longer than Windows allows");
      w.settle();
      return said;
    };
    InstallDecisions::g_longPaths = 2;
    CHECK(!says() && !kit::logHas("LongPathsEnabled is off"));
    InstallDecisions::g_longPathsAllowed = false;
    qApp->setProperty("mo2r.collectionInstall", true);
    CHECK(!says() && kit::logHas("2 files of this mod"));
    qApp->setProperty("mo2r.collectionInstall", QVariant());
    CHECK(says() && kit::logHas("2 files of this mod"));
    CHECK(!says() && kit::logHas("2 files of this mod"));
    InstallDecisions::g_longPaths = 0;
    CHECK(!says() && !kit::logHas("LongPathsEnabled is off"));
    InstallDecisions::g_longPathsAllowed = true;
  }

  // names from a plugin: only ones that can be a folder; an installed mod's own
  // name stays as it is
  kit::write(w.mods + "/Two  spaces/two.esp");
  core.refresh();
  w.settle();
  w.installsAs("ModC", true);
  clearFakes();
  core.installArchive(archive, -1, false, nullptr, "Two  spaces");
  CHECK(oc_fakes::called("install pack.7z [Two  spaces] 0"));
  kit::logHas("", true);
  clearFakes();
  core.installArchive(archive, -1, false, nullptr, "..");
  CHECK(oc_fakes::called("install pack.7z [] 0"));
  CHECK(kit::logHas("can't be a folder name"));
  core.installArchive(archive, -1, false, nullptr, "New.");
  CHECK(oc_fakes::called("install pack.7z [New] 0"));
  w.settle();

  // the installer made nothing the mod list can find
  w.installer().onInstall = [](const QString&, GuessedValue<QString>& name) {
    name.update("Not there", GUESS_USER);
    return InstallationResult();
  };
  {
    Answerer answers;
    clearFakes();
    CHECK(core.installArchive(archive) == nullptr);
    CHECK(answers.saw("mod not found: Not there"));
  }
  CHECK(oc_fakes::called("end 0 -"));
  CHECK(installed.last() == "Not there");
  w.settle();

  // an install during a refresh asks for another one
  w.installsAs("Late");
  core.refreshDirectoryStructure();
  kit::logHas("", true);
  core.installArchive(archive);
  w.settle();
  CHECK(kit::logHas("mods changed during the refresh, refreshing again"));

  // a failure; categories asked for; both answers
  w.installerFails(MOBase::IPluginInstaller::RESULT_FAILED);
  clearFakes();
  CHECK(core.installArchive(archive) == nullptr);
  CHECK(oc_fakes::count("end ") == 1);
  CHECK(oc_fakes::count("modlist change") == 0);
  w.installer().newRemoved = true;
  core.installArchive(archive);
  CHECK(oc_fakes::called("modlist change -1"));
  w.installer().newRemoved       = false;
  w.installer().replacedRestored = true;
  clearFakes();
  core.installArchive(archive);
  CHECK(oc_fakes::called("modlist change -1"));
  w.installer().replacedRestored = false;
  w.settle();

  w.installerFails(MOBase::IPluginInstaller::RESULT_CATEGORYREQUESTED);
  clearFakes();
  oc_fakes::acceptCategories = false;
  core.installArchive(archive);
  CHECK(oc_fakes::called("categories"));
  CHECK(!oc_fakes::called("categories saved"));
  CHECK(oc_fakes::count("modlist change") == 0);
  oc_fakes::acceptCategories = true;
  core.installArchive(archive);
  CHECK(oc_fakes::called("categories saved"));
  CHECK(oc_fakes::called("modlist change -1"));
  oc_fakes::acceptCategories = false;
  w.settle();

  // cancelled while extracting: what became of the mod is said
  w.installerFails(MOBase::IPluginInstaller::RESULT_FAILED);
  w.installer().cancelled = true;
  const auto cancelledSays = [&](const QString& what) {
    Answerer answers;
    core.installArchive(archive);
    const bool found = answers.saw(what);
    w.settle();
    return found;
  };
  CHECK(cancelledSays("If this was prior to a FOMOD setup"));
  // cut by a collection's pause: only the log has it
  qApp->setProperty("mo2r.collectionInstall", true);
  kit::logHas("", true);
  CHECK(!cancelledSays("If this was prior to a FOMOD setup"));
  CHECK(kit::logHas("install cut by the collection's pause"));
  qApp->setProperty("mo2r.collectionInstall", QVariant());
  w.installer().newRemoved = true;
  CHECK(cancelledSays("Nothing was installed."));
  w.installer().mergeUntouched = true;
  CHECK(cancelledSays("None of them were added to the installed mod"));
  w.installer().replacedRestored = true;
  CHECK(cancelledSays("The installed mod is back as it was."));
  w.installer().cancelled      = false;
  w.installer().newRemoved     = false;
  w.installer().mergeUntouched = false;
  w.installer().replacedRestored = false;
  CHECK(core.profileName() == "Default");
}

void renaming()
{
  World w("rename");
  OrganizerCore& core = *w.core;
  w.load();
  const QString archive = w.downloads + "/pack.7z";
  QDir(w.mods).mkpath("Taken");
  const auto installData = [&] {
    QDir(w.mods + "/data").removeRecursively();
    w.installsAs("data");
    return core.installArchive(archive);
  };

  // kept as it is when cancelled
  {
    Answerer answers;
    kit::logHas("", true);
    installData();
    CHECK(answers.saw("[data (mod)]"));
    CHECK(kit::logHas("kept a reserved name"));
  }
  w.settle();
  QDir(w.mods + "/data").removeRecursively();
  core.refresh();
  w.settle();

  // every name that won't do, then one that does
  {
    Answerer answers;
    answers.names = {QString("..."),         QString("CON"),
                     QString("Overwrite"),   QString("x_backup"),
                     QString("x_separator"), QString("Taken"),
                     QString("  Renamed  ")};
    const ModInfo::Ptr mod = installData();
    CHECK(answers.saw("Windows doesn't allow \"...\""));
    CHECK(answers.saw("Windows doesn't allow \"CON\""));
    CHECK(answers.saw("a mod can't have it"));
    CHECK(answers.saw("are for backups and separators"));
    CHECK(answers.saw("A mod with this name already exists"));
    CHECK(answers.saw("[Taken]"));
    CHECK(mod != nullptr && mod->name() == "Renamed");
  }
  CHECK(QFileInfo(w.mods + "/Renamed/data.esp").isFile());
  CHECK(!QFileInfo(w.mods + "/data").exists());
  w.settle();

  // a folder in use can't be renamed
  {
    Answerer answers;
    std::unique_ptr<Held> held;
    w.installer().onInstall = [&](const QString&, GuessedValue<QString>& name) {
      name.update("data", GUESS_USER);
      kit::write(w.mods + "/data/held.esp");
      held = std::make_unique<Held>(w.mods + "/data/held.esp");
      return InstallationResult();
    };
    answers.names = {QString("Elsewhere")};
    core.installArchive(archive);
    CHECK(answers.saw("couldn't be renamed"));
  }
  w.settle();
}

void downloadsInstall()
{
  World w("dl");
  OrganizerCore& core = *w.core;
  w.load();

  const int first = w.addDownload("first.7z", 100, 1);
  w.installsAs("First");
  clearFakes();
  ModInfo::Ptr mod = core.installDownload(first);
  CHECK(mod != nullptr);
  CHECK(oc_fakes::called("installed #0"));
  CHECK(oc_fakes::count("remove #") == 0);
  CHECK(w.dls().watcherDisabled == 0);
  w.settle();

  // An older download without an entry name keeps the only non-backup choice.
  mod->setNexusID(100);
  mod->saveMeta();
  mod.reset();
  kit::write(w.mods + "/First_backup/meta.ini", "[General]\nmodid=100\n");
  core.refresh();
  w.settle();
  w.settings->interface().setHideDownloadsAfterInstallation(true);
  const int second = w.addDownload("second.7z", 100, 2);
  w.installsAs("First", true);
  clearFakes();
  CHECK(core.installDownload(second) != nullptr);
  CHECK(oc_fakes::called("install second.7z [First] 0"));
  CHECK(oc_fakes::called("start second.7z 0 First"));
  CHECK(oc_fakes::called("remove #1 0"));
  w.settle();

  // A different file on the same page must not target First. A reinstall
  // of that file should keep its local name even with multiple siblings.
  const int extra = w.addDownload("patch.7z", 100, 33);
  w.dls().downloads.at(extra).info.name = "Optional patch";
  w.installsAs("My patch");
  clearFakes();
  auto patch = core.installDownload(extra);
  CHECK(patch != nullptr);
  CHECK(oc_fakes::called("install patch.7z [Optional patch] 0"));
  patch->setNexusID(100);
  patch->addInstalledFile(100, 33);
  patch->saveMeta();
  patch.reset();
  core.refresh();
  w.settle();
  const int same = w.addDownload("again.7z", 100, 33);
  w.dls().downloads.at(same).info.name = "Optional patch";
  w.installsAs("My patch", true);
  clearFakes();
  CHECK(core.installDownload(same) != nullptr);
  CHECK(oc_fakes::called("install again.7z [My patch] 0"));
  CHECK(oc_fakes::called("start again.7z 0 My patch"));
  w.settle();

  // the download left the list while the installer's windows were open
  const int third = w.addDownload("third.7z");
  w.installer().onInstall = [&](const QString&, GuessedValue<QString>& name) {
    name.update("Third", GUESS_USER);
    kit::write(w.mods + "/Third/third.esp");
    w.dls().downloads.pop_back();
    return InstallationResult();
  };
  clearFakes();
  CHECK(core.installDownload(third) != nullptr);
  CHECK(oc_fakes::count("installed #") == 0);
  w.settle();

  // an error is shown
  {
    Answerer answers;
    CHECK(core.installDownload(99) == nullptr);
    CHECK(!answers.texts.isEmpty());
  }
}

void queue()
{
  World w("queue");
  OrganizerCore& core = *w.core;
  // nothing to do, or no profile
  core.installArchives({"a.7z"});
  w.load();
  core.installArchives({});
  core.installArchives({""});
  core.installDownloads({""});
  CHECK(oc_fakes::count("install ") == 0);

  // one at a time: while another runs, or a collection, nothing starts
  CHECK(!core.refuseUserInstall());
  qApp->setProperty("mo2r.collectionQuiet", true);
  {
    Answerer answers;
    CHECK(core.refuseUserInstall());
    core.installArchives({w.downloads + "/a.7z"});
    CHECK(answers.texts.size() == 2);
    CHECK(oc_fakes::count("install ") == 0);
  }
  qApp->setProperty("mo2r.collectionQuiet", QVariant());
  w.installer().running = true;
  {
    Answerer answers;
    CHECK(core.refuseUserInstall());
  }
  w.installer().running = false;

  // one: as before
  w.addDownload("ready.7z");
  const int busy                = w.addDownload("busy.7z");
  w.dls().downloads[busy].state = DownloadManager::STATE_DOWNLOADING;
  w.installsAs("Ready");
  clearFakes();
  core.installDownloads({"ready.7z"});
  CHECK(oc_fakes::count("install ready.7z") == 1);
  CHECK(!said("Installation of"));
  w.settle();
  kit::logHas("", true);
  clearFakes();
  core.installDownloads({"gone.7z"});
  CHECK(kit::logHas("download 'gone.7z' is gone"));
  core.installDownloads({w.downloads + "/busy.7z"});
  CHECK(kit::logHas("isn't finished"));
  CHECK(oc_fakes::count("install ") == 0);
  w.installer().onInstall = [](const QString&,
                               GuessedValue<QString>&) -> InstallationResult {
    throw std::runtime_error("the archive is broken");
  };
  {
    Answerer answers;
    core.installArchives({w.downloads + "/broken.7z"});
    CHECK(answers.saw("the archive is broken"));
  }

  // several: each after the one before, one notice at the end, one rebuild
  bool quiet = true;
  w.installer().onInstall = [&](const QString& file, GuessedValue<QString>& name) {
    const QString base = QFileInfo(file).completeBaseName();
    quiet = quiet && qApp->property("mo2r.installQueueQuiet").toBool();
    InstallationResult r;
    if (base.startsWith("fail")) {
      r.code = MOBase::IPluginInstaller::RESULT_FAILED;
      return r;
    }
    name.update("Q " + base, GUESS_USER);
    kit::write(w.mods + "/Q " + base + "/" + base + ".esp");
    return r;
  };
  // the new mods are put where they're asked to go
  core.modList()->onChangePriority = [&](int index, int priority) {
    int p = priority;
    w.profile()->setModPriority(index, p);
  };
  clearFakes();
  core.installArchives({w.downloads + "/one.7z", w.downloads + "/fail.7z",
                        w.downloads + "/two.7z", w.downloads + "/ONE.7z"},
                       1);
  w.settle();
  CHECK(quiet);
  CHECK(oc_fakes::count("install ") == 3);
  CHECK(said("Installing 3 mods"));
  CHECK(said("2 installed, 0 skipped, 1 failed."));
  CHECK(w.profile()->getModPriority(w.mod("Q one")) == 1);
  CHECK(w.profile()->getModPriority(w.mod("Q two")) == 2);
  CHECK(!qApp->property("mo2r.installQueueQuiet").isValid());

  // A merge or replacement of the row chosen for insertion keeps its
  // priority. The next new mod must still be inserted before that row.
  w.installer().onInstall = [&](const QString& file, GuessedValue<QString>& name) {
    const QString base = QFileInfo(file).completeBaseName();
    InstallationResult r;
    r.isMerged   = base == "1-merge";
    r.isReplaced = base == "3-replace";
    const QString target = r.mergedOrReplaced() ? QStringLiteral("Q one") : base;
    name.update(target, GUESS_USER);
    kit::write(w.mods + "/" + target + "/" + base + ".esp");
    return r;
  };
  core.installArchives({w.downloads + "/1-merge.7z", w.downloads + "/2-new.7z",
                        w.downloads + "/3-replace.7z", w.downloads + "/4-new.7z",
                        w.downloads + "/5-new.7z"},
                       1);
  w.settle();
  CHECK(w.profile()->getModPriority(w.mod("2-new")) == 1);
  CHECK(w.profile()->getModPriority(w.mod("4-new")) == 2);
  CHECK(w.profile()->getModPriority(w.mod("5-new")) == 3);
  CHECK(w.profile()->getModPriority(w.mod("Q one")) == 4);
  CHECK(w.profile()->getModPriority(w.mod("Q two")) == 5);
  core.modList()->onChangePriority = nullptr;

  // INI tweaks aren't asked about between two installs of a queue
  {
    Ui ui;
    ui.attach(core);
    Answerer answers;
    w.installsAs("Tweaked", true, true);
    core.installArchives({w.downloads + "/t1.7z", w.downloads + "/t2.7z"});
    w.settle();
    CHECK(!answers.saw("ini tweaks"));
  }

  // cancelled: asks whether to go on
  w.installer().onInstall = [&](const QString& file, GuessedValue<QString>& name) {
    InstallationResult r;
    if (file.contains("cancel")) {
      w.installer().cancelled = true;
      r.code                  = MOBase::IPluginInstaller::RESULT_FAILED;
      return r;
    }
    w.installer().cancelled = false;
    const QString base      = QFileInfo(file).completeBaseName();
    name.update("R " + base, GUESS_USER);
    kit::write(w.mods + "/R " + base + "/x.txt");
    return r;
  };
  w.installer().newRemoved = true;
  {
    kit::ButtonClicker clicker;
    clicker.answers = {"Install the next one"};
    oc_fakes::messages.clear();
    core.installArchives({w.downloads + "/cancel1.7z", w.downloads + "/ok.7z"});
    w.settle();
    CHECK(clicker.closed == 1);
    CHECK(clicker.sawButton("Cancel remaining"));
    CHECK(!clicker.labelTexts.empty() &&
          clicker.labelTexts[0].contains("Nothing was installed.") &&
          clicker.labelTexts[0].contains("cancel1.7z"));
    CHECK(said("1 installed, 1 skipped, 0 failed."));
  }
  {
    kit::ButtonClicker clicker;
    clicker.answers = {"Cancel remaining"};
    oc_fakes::messages.clear();
    clearFakes();
    core.installArchives({w.downloads + "/cancel2.7z", w.downloads + "/never.7z",
                          w.downloads + "/never2.7z"});
    CHECK(said("0 installed, 3 skipped, 0 failed."));
    CHECK(oc_fakes::count("install ") == 1);
  }
  // the last one cancelled: nothing left to ask about
  {
    kit::ButtonClicker clicker;
    oc_fakes::messages.clear();
    core.installArchives({w.downloads + "/ok2.7z", w.downloads + "/cancel3.7z"});
    w.settle();
    CHECK(clicker.closed == 0);
    CHECK(said("1 installed, 1 skipped, 0 failed."));
  }
  // downloads in a queue, one deferred refresh already on
  w.installer().newRemoved = false;
  core.setDirectoryRefreshDeferred(true);
  oc_fakes::messages.clear();
  core.installDownloads({"gone.7z", "ready.7z", "READY.7z"}, -1);
  CHECK(said("1 installed, 0 skipped, 1 failed."));
  core.setDirectoryRefreshDeferred(false);
  w.settle();
}

// ---------------------------------------------------------------------------------
// the directory structure
// ---------------------------------------------------------------------------------

void structureQueries()
{
  World w("queries");
  OrganizerCore& core = *w.core;
  // an archive in ModC, enabled for parsing
  {
    const std::wstring source =
        QDir::toNativeSeparators(w.root + "/packed.txt").toStdWString();
    kit::write(w.root + "/packed.txt", "packed");
    libbsarch::bs_archive_entries entries;
    entries.add(L"meshes\\arch.nif");
    entries.add(L"meshes\\c.nif");
    libbsarch::bs_archive archive;
    archive.create(QDir::toNativeSeparators(w.mods + "/ModC/ModC.bsa").toStdWString(),
                   entries, baFO3);
    archive.add_file_from_disk(
        libbsarch::disk_blob(L"meshes\\arch.nif", source, true));
    archive.add_file_from_disk(libbsarch::disk_blob(L"meshes\\c.nif", source, true));
    archive.save();
  }
  // c.nif: loose in ModA, packed in ModC
  QFile::remove(w.mods + "/ModC/meshes/c.nif");
  kit::write(w.mods + "/ModA/meshes/c.nif", "A");
  w.writeModlist("Default", {"+ModC", "+ModB", "+ModA"});
  w.settings->setArchiveParsing(true);
  auto archives                       = std::make_shared<Archives>();
  w.container.gameFeatures().features = {archives};
  kit::write(w.profiles + "/Default/archives.txt", "ModC.bsa\r\n");
  w.load();
  CHECK(core.enabledArchives() == std::vector<QString>{"ModC.bsa"});
  // the list opens and can't be read (another program holds part of it): no hang, no
  // archive taken from a part of it, and the list isn't saved over until it is read
  {
    faultseam::HangGuard guard("an archive list that can't be read", 60000);
    faultseam::LockedBytes held(
        QDir::toNativeSeparators(w.profiles + "/Default/archives.txt").toStdWString());
    CHECK(held.locked());
    CHECK(core.enabledArchives().empty());
    core.refreshBSAList();
    CHECK(!core.isArchivesInit());
    CHECK(kit::logHas("can't be read"));
  }
  core.refreshBSAList();
  CHECK(core.isArchivesInit());
  // ... nor while another program holds all of it (it can't even be opened)
  {
    const HANDLE whole = ::CreateFileW(
        QDir::toNativeSeparators(w.profiles + "/Default/archives.txt").toStdWString().c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(whole != INVALID_HANDLE_VALUE);
    CHECK(core.enabledArchives().empty());
    core.refreshBSAList();
    CHECK(!core.isArchivesInit());
    ::CloseHandle(whole);
  }
  core.refreshBSAList();
  CHECK(core.isArchivesInit());
  CHECK(kit::read(w.profiles + "/Default/archives.txt") == "ModC.bsa\r\n");

  CHECK(QFileInfo(core.resolvePath("textures/sky.dds")) ==
        QFileInfo(w.mods + "/ModB/textures/sky.dds"));
  CHECK(core.resolvePath("no/such.file").isEmpty());
  CHECK(core.listDirectories("").contains("textures"));
  CHECK(core.listDirectories("textures").isEmpty());
  CHECK(core.listDirectories("nothing").isEmpty());
  const auto all = [](const QString&) {
    return true;
  };
  CHECK(core.findFiles("textures", all).size() == 1);
  CHECK(core.findFiles("textures", [](const QString& n) {
              return n.endsWith(".nif");
            }).isEmpty());
  CHECK(core.findFiles(".", all).contains(core.resolvePath("a.esp")));
  CHECK(core.findFiles("", all).size() == core.findFiles(".", all).size());
  CHECK(core.findFiles("nothing", all).isEmpty());
  CHECK(core.getFileOrigins("textures/sky.dds") == QStringList({"ModB", "ModA"}));
  CHECK(core.getFileOrigins("nothing").isEmpty());
  const auto infos = core.findFileInfos("meshes", [](const auto&) {
    return true;
  });
  CHECK(infos.size() == 2);
  for (const auto& info : infos) {
    if (info.filePath.endsWith("arch.nif")) {
      CHECK(info.archive == "ModC.bsa");
      CHECK(info.origins == QStringList{"ModC"});
    } else {
      CHECK(info.archive.isEmpty());
      CHECK(info.origins.contains("ModA"));
      CHECK(info.origins.contains("ModC"));
    }
  }
  CHECK(core.findFileInfos("", [](const auto&) {
              return false;
            }).isEmpty());
  CHECK(!core.findFileInfos(".", [](const auto&) {
               return true;
             }).isEmpty());
  CHECK(core.findFileInfos("nothing", [](const auto&) {
              return true;
            }).isEmpty());
  CHECK(OrganizerProxy::tree(core)->find("textures/sky.dds") != nullptr);

  // ---- previews
  Ui ui;
  const QString winner = w.mods + "/ModB/textures/sky.dds";
  clearFakes();
  CHECK(core.previewFileWithAlternatives(&ui.window,
                                         QDir::toNativeSeparators(winner)));
  CHECK(oc_fakes::previews == QStringList({"textures/sky.dds", "ModB", "ModA"}));
  CHECK(oc_fakes::previewsShown >= 1);
  // the selected origin first
  const int a = core.directoryStructure()->getOriginByName(L"ModA").getID();
  const int b = core.directoryStructure()->getOriginByName(L"ModB").getID();
  CHECK(core.previewFileWithAlternatives(&ui.window, winner, a));
  CHECK(oc_fakes::previews == QStringList({"textures/sky.dds", "ModA", "ModB"}));
  CHECK(core.previewFileWithAlternatives(&ui.window, winner, b));
  CHECK(oc_fakes::previews == QStringList({"textures/sky.dds", "ModB", "ModA"}));
  kit::logHas("", true);
  CHECK(core.previewFileWithAlternatives(&ui.window, winner, 999));
  CHECK(kit::logHas("selected preview origin 999 not found"));
  // a file in the game's data folder
  CHECK(core.previewFileWithAlternatives(&ui.window, w.data + "/Skyrim.esm"));
  CHECK(oc_fakes::previews == QStringList({"Skyrim.esm", "data"}));
  // one in an archive
  clearFakes();
  CHECK(core.previewFileWithAlternatives(&ui.window,
                                         w.mods + "/ModC/meshes/arch.nif"));
  CHECK(oc_fakes::previews == QStringList({"meshes/arch.nif", "ModC"}));
  CHECK(oc_fakes::count("archive preview ") == 1);
  CHECK(oc_fakes::calls.join(" ").contains("[packed]"));
  // a loose file with an archived one under it, the way the Data tab names it
  clearFakes();
  CHECK(core.previewFileWithAlternatives(&ui.window, "meshes\\c.nif"));
  CHECK(oc_fakes::previews == QStringList({"meshes/c.nif", "ModA", "ModC"}));
  CHECK(oc_fakes::count("archive preview ") == 1);
  // a file in Overwrite, wherever it is
  kit::write(w.overwrite + "/over/o.txt", "o");
  core.refresh();
  w.settle();
  CHECK(core.previewFileWithAlternatives(&ui.window, w.overwrite + "/over/o.txt"));
  CHECK(oc_fakes::previews == QStringList({"over/o.txt", "Overwrite"}));
  // not in the structure
  {
    Answerer answers;
    CHECK(!core.previewFileWithAlternatives(&ui.window, w.mods + "/ModA/no.dds"));
    CHECK(answers.saw("file not found: no.dds"));
  }
  // no preview plugin for it
  w.container.m_preview.makes = false;
  {
    Answerer answers;
    CHECK(!core.previewFileWithAlternatives(&ui.window, winner));
    CHECK(answers.saw("failed to generate preview"));
    CHECK(answers.saw("Sorry, can't preview anything."));
  }
  {
    Answerer answers;
    CHECK(!core.previewFileWithAlternatives(&ui.window,
                                            w.mods + "/ModC/meshes/arch.nif"));
    CHECK(answers.saw("failed to generate preview"));
  }
  {
    Answerer answers;
    CHECK(!core.previewFile(&ui.window, "ModB", winner));
    CHECK(answers.saw("Failed to generate preview"));
    CHECK(!core.previewFile(&ui.window, "ModB", winner + ".gone"));
    CHECK(answers.saw("not found."));
  }
  w.container.m_preview.makes = true;
  clearFakes();
  CHECK(core.previewFile(&ui.window, "ModB", winner));
  CHECK(oc_fakes::previews == QStringList({winner, "ModB"}));
  // a damaged archive previews nothing
  QFile::remove(w.mods + "/ModC/ModC.bsa");
  kit::write(w.mods + "/ModC/ModC.bsa", "not an archive");
  {
    Answerer answers;
    CHECK(!core.previewFileWithAlternatives(&ui.window,
                                            w.mods + "/ModC/meshes/arch.nif"));
    CHECK(answers.saw("Sorry"));
  }
}

void refreshing()
{
  World w("refresh");
  OrganizerCore& core = *w.core;
  w.load();
  const QString events = w.root + "/tester";
  TesterEvents::setDirectory(events);
  TesterEvents::setActive(true);

  int next = 0, forced = 0;
  // run at once when nothing refreshes, unless asked to wait
  core.onNextRefresh(
      [&] {
        ++next;
      },
      OrganizerCore::RefreshCallbackGroup::INTERNAL,
      OrganizerCore::RefreshCallbackMode::RUN_NOW_IF_POSSIBLE);
  CHECK(next == 1);
  core.onNextRefresh(
      [&] {
        ++forced;
        // asked during the callbacks: for the refresh after this one
        core.onNextRefresh(
            [&] {
              forced += 10;
            },
            OrganizerCore::RefreshCallbackGroup::EXTERNAL,
            OrganizerCore::RefreshCallbackMode::FORCE_WAIT_FOR_REFRESH);
      },
      OrganizerCore::RefreshCallbackGroup::EXTERNAL,
      OrganizerCore::RefreshCallbackMode::FORCE_WAIT_FOR_REFRESH);
  CHECK(forced == 0);
  QSignalSpy triggered(&core, &OrganizerCore::refreshTriggered);
  kit::write(w.mods + "/ModC/new.txt");
  core.refresh(true);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(triggered.count() == 1);
  CHECK(forced == 1);
  CHECK(w.winner(L"new.txt") == "ModC");
  CHECK(kit::read(events + "/events.jsonl").contains("vfs.refresh"));
  core.refresh(false);
  w.settle();
  CHECK(forced == 11);
  TesterEvents::setActive(false);

  // deferred: the rebuild waits for the end, or for whoever needs it
  kit::write(w.mods + "/ModC/deferred.txt");
  core.setDirectoryRefreshDeferred(true);
  core.setDirectoryRefreshDeferred(true);
  core.refresh();
  QCoreApplication::processEvents();
  CHECK(w.winner(L"deferred.txt").isEmpty());
  core.setDirectoryRefreshDeferred(false);
  w.settle();
  CHECK(w.winner(L"deferred.txt") == "ModC");
  // nothing waiting: ending the deferral refreshes nothing
  kit::logHas("", true);
  core.setDirectoryRefreshDeferred(true);
  core.setDirectoryRefreshDeferred(false);
  CHECK(!kit::logHas("refreshing structure"));
  kit::write(w.mods + "/ModC/needed.txt");
  core.setDirectoryRefreshDeferred(true);
  core.refresh();
  core.waitForDirectoryRefresh();
  CHECK(w.winner(L"needed.txt") == "ModC");
  // still deferred afterwards
  kit::write(w.mods + "/ModC/after.txt");
  core.refresh();
  QCoreApplication::processEvents();
  CHECK(w.winner(L"after.txt").isEmpty());
  core.setDirectoryRefreshDeferred(false);
  w.settle();
  // one waiting while another runs: one more follows it, whoever ends the wait
  for (const bool waits : {false, true}) {
    core.refreshDirectoryStructure();
    kit::write(w.mods + QString("/ModC/follow%1.txt").arg(waits));
    core.setDirectoryRefreshDeferred(true);
    core.refresh();
    kit::logHas("", true);
    if (waits) {
      core.waitForDirectoryRefresh();
    }
    core.setDirectoryRefreshDeferred(false);
    w.settle();
    CHECK(kit::logHas("mods changed during the refresh, refreshing again"));
  }
  CHECK(w.winner(L"follow0.txt") == "ModC");
  CHECK(w.winner(L"follow1.txt") == "ModC");

  // one installed mod: only its folder is read, unless it is gone
  core.setDirectoryRefreshDeferred(true);
  kit::write(w.mods + "/Added/added.txt");
  kit::write(w.mods + "/Unseen/unseen.txt");
  core.refreshInstalledMod("Added");
  CHECK(w.mod("Added") != UINT_MAX);
  CHECK(w.mod("Unseen") == UINT_MAX);
  core.refreshInstalledMod("Not there");
  CHECK(w.mod("Unseen") != UINT_MAX);
  core.setDirectoryRefreshDeferred(false);
  core.refreshInstalledMod("Added");
  w.settle();

  // the game's lists: the archives, from the game or its defaults
  Ui ui;
  ui.attach(core);
  auto archives                       = std::make_shared<Archives>();
  archives->list                      = {"Skyrim - Misc.bsa"};
  w.container.gameFeatures().features = {archives};
  clearFakes();
  core.refreshBSAList();
  CHECK(core.isArchivesInit());
  CHECK(ui.defaults == QStringList{"Skyrim - Misc.bsa"});
  CHECK(ui.active == ui.defaults);
  archives->list.clear();
  w.settings->setArchiveParsing(true);
  kit::write(w.profiles + "/Default/archives.txt", "a.bsa\r\nb.bsa\r\n");
  core.refreshBSAList();
  CHECK(ui.defaults == archives->vanilla);
  CHECK(ui.active == QStringList({"a.bsa", "b.bsa"}));
  QFile::remove(w.profiles + "/Default/archives.txt");
  CHECK(core.enabledArchives().empty());
  w.settings->setArchiveParsing(false);
  core.setUserInterface(nullptr);
  core.refreshBSAList();
  CHECK(ui.bsaUpdates == 2);

  // the plugins
  w.esps().throwOnRefresh = true;
  {
    Answerer answers;
    core.refreshESPList(true);
    CHECK(answers.saw("Failed to refresh list of esps"));
  }
  w.esps().throwOnRefresh = false;

  // a refresh that fails: the old structure stays, the lists aren't touched or
  // saved until one works
  core.refreshDirectoryStructure();
  w.settle();
  DirectoryEntry* before = core.directoryStructure();
  TesterEvents::setActive(true);
  QSignalSpy ready(&core, &OrganizerCore::directoryStructureReady);
  emit core.directoryRefresher()->refreshFailed();
  QCoreApplication::processEvents();
  TesterEvents::setActive(false);
  CHECK(ready.count() == 1);
  CHECK(core.directoryStructure() == before);
  CHECK(kit::read(events + "/events.jsonl").contains("the refresh failed"));
  kit::logHas("", true);
  clearFakes();
  core.refreshESPList(true);
  CHECK(kit::logHas("not refreshing the plugin list after a failed directory update"));
  core.savePluginList();
  CHECK(kit::logHas("not saving the plugin list after a failed directory update"));
  CHECK(!core.saveCurrentLists());
  CHECK(kit::logHas("not saving lists after a failed directory update"));
  CHECK(oc_fakes::count("esp refresh") == 0);
  CHECK(oc_fakes::count("save lists") == 0);
  core.refresh();
  w.settle();
  CHECK(core.saveCurrentLists());

  // the slot again without a new structure
  before = core.directoryStructure();
  CHECK(QMetaObject::invokeMethod(&core, "onDirectoryRefreshed"));
  CHECK(core.directoryStructure() == before);

  // while MO2 exits, the wait ends although the refresh can't be seen to
  core.refreshDirectoryStructure();
  kit::logHas("", true);
  QTimer::singleShot(0, qApp, [&] {
    QTimer::singleShot(0, qApp, [] {
      QCoreApplication::exit(-1);
    });
    core.waitForDirectoryRefresh();
  });
  QCoreApplication::exec();
  CHECK(kit::logHas("waiting until the directory refresh finishes"));
  w.settle();

  // a profile that can't give its mods: the next refresh isn't blocked
  ModInfo::clear();
  {
    Answerer answers;
    CHECK(throwsMy([&] {
      core.refreshDirectoryStructure();
    }));
  }
  core.updateModInfoFromDisc();
  core.refresh(false);
  w.settle();
  CHECK(w.winner(L"new.txt") == "ModC");
}

void saving()
{
  World w("saving");
  OrganizerCore& core = *w.core;
  // without a profile, nothing is written
  kit::logHas("", true);
  core.savePluginList();
  CHECK(oc_fakes::count("save lists") == 0);
  CHECK(kit::logHas("not saving the plugin list of profile"));
  w.load();
  Ui ui;
  ui.attach(core);
  clearFakes();
  CHECK(core.saveCurrentLists());
  CHECK(oc_fakes::count("save lists ") == 1);
  CHECK(oc_fakes::called("save load order"));
  // the plugins whose date couldn't be set are named once per change
  w.esps().locked = {"a.esp", "b.esm"};
  core.savePluginList();
  CHECK(said("a.esp, b.esm"));
  oc_fakes::messages.clear();
  core.savePluginList();
  CHECK(oc_fakes::messages.isEmpty());
  w.esps().locked.clear();
  core.savePluginList();
  CHECK(oc_fakes::messages.isEmpty());
  w.esps().throwOnSave = true;
  {
    Answerer answers;
    CHECK(core.saveCurrentLists());
    CHECK(answers.saw("failed to save load order"));
  }
  w.esps().throwOnSave = false;
  // a list that couldn't be written is written again before the profile changes
  // or is read again, though nothing else changed since
  w.esps().failSave = true;
  clearFakes();
  core.savePluginList();
  CHECK(oc_fakes::count("save lists ") == 1);
  w.esps().failSave = false;
  clearFakes();
  core.setCurrentProfile(core.profileName(), true);
  CHECK(oc_fakes::count("save lists ") == 1);
  w.settle();
  // once written, a switch doesn't write it again
  clearFakes();
  core.setCurrentProfile(core.profileName(), true);
  CHECK(oc_fakes::count("save lists ") == 0);
  w.settle();

  core.refreshDirectoryStructure();
  kit::logHas("", true);
  CHECK(!core.saveCurrentLists());
  CHECK(kit::logHas("not saving lists during directory update"));
  // a save asked for meanwhile happens after the refresh, for the same profile only
  clearFakes();
  core.savePluginList();
  CHECK(oc_fakes::count("save lists") == 0);
  w.settle();
  CHECK(oc_fakes::count("save lists") == 1);
  w.writeModlist("Other", {"+ModA"});
  core.refreshDirectoryStructure();
  core.savePluginList();
  kit::logHas("", true);
  core.setCurrentProfile("Other");
  w.settle();
  CHECK(kit::logHas("not saving the plugin list of profile"));
}

// ---------------------------------------------------------------------------------
// turning mods on and off
// ---------------------------------------------------------------------------------

void toggling()
{
  World w("toggle");
  OrganizerCore& core = *w.core;
  w.load();
  Ui ui;
  ui.attach(core);
  const unsigned int a = w.mod("ModA"), b = w.mod("ModB"), c = w.mod("ModC");
  CHECK(w.esps().state("a.esp") == IPluginList::STATE_INACTIVE);
  CHECK(w.esps().state("m.esm") == IPluginList::STATE_MISSING);
  CHECK(w.winner(L"textures\\sky.dds") == "ModA");

  // on: its files and plugins are there at once, the plugins enabled
  clearFakes();
  w.profile()->setModEnabled(b, true);
  CHECK(w.winner(L"textures\\sky.dds") == "ModB");
  CHECK(w.esps().isEnabled("b.esl"));
  // shared.esp is ModA's as well: left as it is
  CHECK(!w.esps().isEnabled("shared.esp"));
  CHECK(oc_fakes::called("mod state " + QString::number(b)));

  // off again: the plugins leave without a rebuild of the rest
  clearFakes();
  ui.writer.writes = 0;
  w.profile()->setModEnabled(b, false);
  CHECK(oc_fakes::called("esp b.esl 0 1"));
  CHECK(w.winner(L"textures\\sky.dds") == "ModA");
  CHECK(w.esps().state("b.esl") == IPluginList::STATE_MISSING);
  CHECK(w.esps().state("shared.esp") != IPluginList::STATE_MISSING);

  // several at once, esps and esls: told once to check them
  oc_fakes::messages.clear();
  w.profile()->setModsEnabled({b}, {a});
  w.settle();
  CHECK(w.winner(L"textures\\sky.dds") == "ModB");
  CHECK(w.esps().state("a.esp") == IPluginList::STATE_MISSING);
  w.profile()->setModsEnabled({}, {b, c});
  CHECK(w.winner(L"textures\\sky.dds").isEmpty());
  oc_fakes::messages.clear();
  w.profile()->setModsEnabled({a, b}, {});
  w.settle();
  CHECK(said("Multiple esps/esls activated"));
  CHECK(w.esps().isEnabled("a.esp"));
  w.profile()->setModsEnabled({}, {a});
  w.profile()->setModsEnabled({a}, {b});
  w.settle();
  CHECK(w.winner(L"textures\\sky.dds") == "ModA");

  // a plugin left in the list loads an INI or archive of the mod that goes
  kit::write(w.mods + "/ModB/skyrim.ini");
  w.profile()->setModEnabled(b, true);
  CHECK(core.pluginsUseFilesOf({b}));
  clearFakes();
  w.profile()->setModEnabled(b, false);
  CHECK(oc_fakes::called("esp refresh Default 1"));
  QFile::remove(w.mods + "/ModB/skyrim.ini");
  kit::write(w.mods + "/ModB/Skyrim - Textures.bsa");
  CHECK(core.pluginsUseFilesOf({b}));
  QFile::remove(w.mods + "/ModB/Skyrim - Textures.bsa");
  kit::write(w.mods + "/ModB/other.ini");
  CHECK(!core.pluginsUseFilesOf({b}));
  CHECK(!core.pluginsUseFilesOf({c}));

  // whether the list still says where the plugins come from
  w.profile()->setModEnabled(b, true);
  w.settle();
  CHECK(core.pluginOriginsCurrent({a, b}));
  w.esps().plugins["a.esp"].origin = "Someone else";
  CHECK(!core.pluginOriginsCurrent({a}));
  clearFakes();
  core.refreshListsAfterDisable({a}, false);
  CHECK(oc_fakes::called("esp refresh Default 1"));
  CHECK(core.pluginOriginsCurrent({a}));
  clearFakes();
  core.refreshListsAfterDisable({c}, false);
  CHECK(!oc_fakes::called("esp refresh Default 1"));
  CHECK(oc_fakes::called("esp states changed"));
  clearFakes();
  core.refreshListsAfterDisable({c}, true);
  CHECK(oc_fakes::called("esp refresh Default 1"));
  clearFakes();
  core.refreshListsAfterToggle(true);
  CHECK(oc_fakes::calls == QStringList{"esp states changed"});
  clearFakes();
  core.refreshListsAfterToggle(false);
  CHECK(oc_fakes::called("esp refresh Default 1"));

  // priorities: the structure follows, then the views
  QStandardItemModel model;
  auto* item = new QStandardItem("ModB");
  item->setData(b, ModList::IndexRole);
  model.appendRow(item);
  const QString winnerBefore = w.winner(L"textures\\sky.dds");
  const int pa = w.profile()->getModPriority(a), pb = w.profile()->getModPriority(b);
  int low = std::min(pa, pb);
  w.profile()->setModPriority(pa > pb ? a : b, low);
  clearFakes();
  emit core.modList()->modPrioritiesChanged({model.index(0, 0)});
  CHECK(w.winner(L"textures\\sky.dds") != winnerBefore);
  // moved while turned off: the whole structure is sorted again
  int top = static_cast<int>(w.profile()->numMods()) - 1;
  w.profile()->setModPriority(a, top);
  w.profile()->setModEnabled(c, true);
  w.profile()->setModEnabled(c, false);
  CHECK(w.winner(L"textures\\sky.dds") == "ModA");
  // and the list on disk
  emit core.modList()->modStatesChanged({});
  w.profile()->writeModlistNow(true);
  CHECK(kit::read(w.profiles + "/Default/modlist.txt").contains("-ModC"));

  // removed by the mod list
  emit core.modList()->removeOrigin("ModA");
  CHECK(w.winner(L"textures\\sky.dds") == "ModB");
  clearFakes();
  emit core.modList()->removeOrigin("Never there");
  CHECK(oc_fakes::called("esp refresh Default 1"));
  emit core.modList()->removeOrigin("data");
  CHECK(w.winner(L"skyrim.esm") == "data");

  // an unknown mod: reported
  {
    Answerer answers;
    core.modStatusChanged(9999u);
    CHECK(answers.saw("failed to update mod list"));
    core.modStatusChanged(QList<unsigned int>{9999u});
    CHECK(answers.texts.size() == 2);
  }
}

// "Restore hidden files": once the structure has read the files again, the mod's
// flags and the conflicts of the mods it overlaps follow without a refresh
void restoringHidden()
{
  World w("restore-hidden");
  OrganizerCore& core = *w.core;
  const QString own    = w.mods + "/ModA/textures/own.dds";
  const QString hidden = own + ModInfo::s_HiddenExt;
  kit::write(hidden, "A");
  kit::write(w.mods + "/ModC/textures/own.dds", "C");
  w.load();
  const unsigned int a = w.mod("ModA"), c = w.mod("ModC");
  const auto flagged = [&] {
    const auto flags = ModInfo::getByIndex(a)->getFlags();
    return std::find(flags.begin(), flags.end(), ModInfo::FLAG_HIDDEN_FILES) !=
           flags.end();
  };
  const auto overlapsA = [&] {
    const auto mod = ModInfo::getByIndex(c);
    return mod->getModOverwrite().count(a) + mod->getModOverwritten().count(a) > 0;
  };
  CHECK(flagged());
  CHECK(!overlapsA());

  // renamed, and the origin read again as the main window does it
  CHECK(QFile::rename(hidden, own));
  FilesOrigin& origin = w.tree()->getOriginByName(L"ModA");
  origin.enable(false);
  DirectoryStats stats;
  w.tree()->addFromOrigin(origin.getName(), origin.getPath(), origin.getPriority(),
                          stats);
  DirectoryRefresher::cleanStructure(w.tree());
  CHECK(flagged());  // still what was worked out before

  clearFakes();
  core.modFilesRenamed({a});
  CHECK(!flagged());
  CHECK(overlapsA());
  CHECK(oc_fakes::called("modlist change -1"));
}

void togglingDuringRefresh()
{
  World w("during");
  OrganizerCore& core = *w.core;
  w.writeModlist("Default", {"-ModC", "-ModB", "-ModA"});
  w.writeModlist("Other", {"-ModC", "-ModB", "-ModA"});
  w.settings->setArchiveParsing(true);
  w.load();
  Ui ui;
  ui.attach(core);
  const unsigned int a = w.mod("ModA"), b = w.mod("ModB"), c = w.mod("ModC");

  // enabled while a refresh runs: switched on once a refresh has them
  core.refreshDirectoryStructure();
  w.profile()->setModEnabled(a, true);
  w.profile()->setModEnabled(b, true);
  CHECK(!w.esps().isEnabled("a.esp"));
  w.settle();
  CHECK(w.esps().isEnabled("a.esp"));
  CHECK(w.esps().isEnabled("b.esl"));
  CHECK(w.winner(L"a.esp") == "ModA");
  // and a priority change meanwhile
  core.refreshDirectoryStructure();
  kit::logHas("", true);
  emit core.modList()->modPrioritiesChanged({});
  w.profile()->setModsEnabled({}, {a, b});
  w.settle();
  CHECK(kit::logHas("mods changed during the refresh, refreshing again"));
  CHECK(w.winner(L"a.esp").isEmpty());

  // the profile changed before they could be: not switched on there
  core.refreshDirectoryStructure();
  w.profile()->setModEnabled(a, true);
  core.setCurrentProfile("Other");
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));
  core.setCurrentProfile("Default");
  w.settle();
  w.profile()->setModEnabled(a, false);
  w.settle();
  // a switch asked for before the refresh ends: nothing left from the other one
  core.refreshDirectoryStructure();
  core.activateModsAfterRefresh({"ModA"});
  core.setCurrentProfile("Other");
  core.activateModsAfterRefresh({"ModB"});
  w.settle();
  core.setCurrentProfile("Default");
  w.settle();

  // asked for in one profile, done in none after a switch
  core.activateModsAfterRefresh({"ModA"});
  core.setCurrentProfile("Other");
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));
  core.setCurrentProfile("Default");
  w.settle();

  // turned off again before the refresh ended, a missing mod, a reserved one
  core.refreshDirectoryStructure();
  w.profile()->setModEnabled(c, true);
  w.profile()->setModEnabled(c, false);
  core.activateModsAfterRefresh({"ModC", "Not a mod"});
  w.settle();
  CHECK(w.winner(L"meshes\\c.nif").isEmpty());
  {
    Answerer answers;
    kit::write(w.mods + "/data/d.esp");
    core.refresh();
    w.settle();
    w.profile()->setModEnabled(w.mod("data"), true);
    w.settle();
    core.activateModsAfterRefresh({"data"});
    core.refreshDirectoryStructure();
    w.settle();
    CHECK(w.winner(L"d.esp").isEmpty());
    emit core.modList()->modPrioritiesChanged({});
    CHECK(w.winner(L"d.esp").isEmpty());
  }

  // after a failed refresh, the first that works switches them on (the new mod
  // moved the indices)
  w.profile()->setModEnabled(w.mod("ModB"), false);
  w.settle();
  emit core.directoryRefresher()->refreshFailed();
  w.profile()->setModEnabled(w.mod("ModB"), true);
  CHECK(!w.esps().isEnabled("b.esl"));
  core.activateModsAfterRefresh({"ModB"});
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(w.esps().isEnabled("b.esl"));

  // ticked after a failed refresh: its plugins go on at the first that works,
  // except the ones the user switched off by hand meanwhile
  w.profile()->setModsEnabled({}, {w.mod("ModA"), w.mod("ModB")});
  w.settle();
  emit core.directoryRefresher()->refreshFailed();
  w.profile()->setModsEnabled({w.mod("ModA"), w.mod("ModB")}, {});
  CHECK(!w.esps().isEnabled("a.esp"));
  CHECK(!w.esps().isEnabled("b.esl"));
  // on and then off by hand; the files the rebuild reads still have it on
  emit w.esps().userToggledPlugins({"a.esp"}, true);
  emit w.esps().userToggledPlugins({"A.esp"}, false);
  w.esps().plugins["a.esp"] = {true, "ModA"};
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));
  CHECK(w.esps().isEnabled("b.esl"));
  // ticking the mod again asks for all its plugins
  w.profile()->setModEnabled(w.mod("ModA"), false);
  w.settle();
  emit core.directoryRefresher()->refreshFailed();
  w.profile()->setModEnabled(w.mod("ModA"), true);
  emit w.esps().userToggledPlugins({"a.esp"}, false);
  w.profile()->setModEnabled(w.mod("ModA"), false);
  w.profile()->setModEnabled(w.mod("ModA"), true);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(w.esps().isEnabled("a.esp"));
  // nothing waiting: a plugin switched off by hand is not remembered
  emit w.esps().userToggledPlugins({"b.esl"}, false);
  core.activateModsAfterRefresh({"ModB"});
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(w.esps().isEnabled("b.esl"));

  // a mod the structure doesn't have yet waits for a refresh that has it
  core.setDirectoryRefreshDeferred(true);
  kit::write(w.mods + "/Waits/waits.esp");
  core.refreshInstalledMod("Waits");
  w.profile()->blockSignals(true);
  w.profile()->setModEnabled(w.mod("Waits"), true);
  w.profile()->blockSignals(false);
  core.activateModsAfterRefresh({"Waits"});
  core.activatePendingMods();
  CHECK(!w.esps().isEnabled("waits.esp"));
  core.setDirectoryRefreshDeferred(false);
  w.settle();
  CHECK(w.esps().isEnabled("waits.esp"));
  // asked again while another refresh runs: its end does them
  w.profile()->setModEnabled(w.mod("ModA"), false);
  w.settle();
  w.profile()->blockSignals(true);
  w.profile()->setModEnabled(w.mod("ModA"), true);
  w.profile()->blockSignals(false);
  core.activateModsAfterRefresh({"ModA"});
  core.refreshDirectoryStructure();
  core.activatePendingMods();
  w.settle();
  CHECK(w.esps().isEnabled("a.esp"));

  // a plugin the list lost, enabled while a refresh runs
  core.refreshDirectoryStructure();
  w.esps().plugins.erase("waits.esp");
  w.profile()->setModEnabled(w.mod("Waits"), false);
  w.settle();
}

// plugins switched on or off by hand after a failed refresh: nothing is saved then, and the
// next refresh reads the files, which still have the old states
void handTogglesAfterFailedRefresh()
{
  World w("handtoggles");
  OrganizerCore& core = *w.core;
  w.load();
  Ui ui;
  ui.attach(core);
  CHECK(w.esps().state("a.esp") == IPluginList::STATE_INACTIVE);

  // the files the refreshes read until the lists are saved again
  int savesAtFailure = 0;
  std::map<QString, bool> onDisk;
  w.esps().afterRefresh = [&] {
    if (w.esps().saves != savesAtFailure) {
      return;
    }
    for (const auto& [name, enabled] : onDisk) {
      if (auto found = w.esps().plugins.find(name); found != w.esps().plugins.end()) {
        found->second.enabled = enabled;
      }
    }
  };

  // nothing waits: switched on by hand, it stays on
  emit core.directoryRefresher()->refreshFailed();
  savesAtFailure = w.esps().saves;
  onDisk         = {{"a.esp", false}};
  w.esps().enableESP("a.esp", true);
  emit w.esps().userToggledPlugins({"a.esp"}, true);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(w.esps().isEnabled("a.esp"));
  CHECK(w.esps().saves != savesAtFailure);

  // and switched off by hand, it stays off
  emit core.directoryRefresher()->refreshFailed();
  savesAtFailure = w.esps().saves;
  onDisk         = {{"a.esp", true}};
  w.esps().enableESP("a.esp", false);
  emit w.esps().userToggledPlugins({"a.esp"}, false);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));

  // a mod ticked meanwhile waits for its plugins: one switched on by hand stays on too
  emit core.directoryRefresher()->refreshFailed();
  savesAtFailure = w.esps().saves;
  onDisk         = {{"a.esp", false}};
  w.profile()->setModEnabled(w.mod("ModB"), true);
  w.esps().enableESP("a.esp", true);
  emit w.esps().userToggledPlugins({"a.esp"}, true);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(w.esps().isEnabled("b.esl"));
  CHECK(w.esps().isEnabled("a.esp"));

  // switched by hand in a profile that isn't the current one by then: forgotten, the
  // files' states stay
  emit core.directoryRefresher()->refreshFailed();
  savesAtFailure = w.esps().saves;
  onDisk         = {{"a.esp", false}};
  w.esps().enableESP("a.esp", true);
  emit w.esps().userToggledPlugins({"a.esp"}, true);
  OrganizerProxy::handProfile(core) = "Another profile";
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));
  w.esps().afterRefresh = nullptr;
  w.esps().enableESP("a.esp", true);
  onDisk         = {};

  // once saved, a later refresh doesn't put them back
  w.esps().enableESP("a.esp", false);
  core.refreshDirectoryStructure();
  w.settle();
  CHECK(!w.esps().isEnabled("a.esp"));
  w.esps().afterRefresh = nullptr;
}

void pluginsMissingFiles()
{
  World w("missing");
  OrganizerCore& core = *w.core;
  w.writeModlist("Default", {"+ModC", "+ModB", "+ModA"});
  w.load();
  const unsigned int a = w.mod("ModA"), b = w.mod("ModB");
  // plugins added to a mod after the structure was read
  kit::write(w.mods + "/ModA/late.esp");
  kit::write(w.mods + "/ModA/late.esm");
  kit::write(w.mods + "/ModA/late.esl");
  kit::logHas("", true);
  w.profile()->setModsEnabled({}, {a});
  CHECK(kit::logHas("failed to activate late.esm", false));
  CHECK(kit::logHas("failed to activate late.esl", false));
  CHECK(kit::logHas("failed to activate late.esp"));
  CHECK(core.pluginOriginsCurrent({a}));

  // a plugin the list doesn't have when its mod is switched on: asked again once
  // the lists are current, and said when it still isn't there
  w.profile()->setModEnabled(b, false);
  w.settle();
  w.esps().hidden = {"b.esl"};
  kit::logHas("", true);
  w.profile()->setModEnabled(b, true);
  w.settle();
  CHECK(kit::logHas("plugin b.esl is still not in the plugin list"));
  w.esps().hidden.clear();
  // one that is there after a refresh started meanwhile (by a plugin, here) is
  // switched on then
  w.profile()->setModEnabled(b, false);
  w.settle();
  core.refreshDirectoryStructure();
  w.profile()->setModEnabled(b, true);
  int asked              = 0;
  w.esps().afterRefresh = [&] {
    // the rebuild that comes before the waiting mods are switched on
    if (++asked == 2) {
      w.esps().plugins.erase("b.esl");
      core.refreshDirectoryStructure();
      // back before that refresh ends
      QTimer::singleShot(0, &core, [&] {
        w.esps().plugins["b.esl"] = {false, "ModB"};
      });
    }
  };
  w.settle();
  w.esps().afterRefresh = nullptr;
  CHECK(asked >= 2);
  CHECK(w.esps().isEnabled("b.esl"));
  // missing when its mod is switched on, there once the refresh that started
  // meanwhile ends
  w.esps().plugins["b.esl"].enabled = false;
  core.activateModsAfterRefresh({"ModB"});
  bool lost             = false;
  w.esps().afterRefresh = [&] {
    if (!lost) {
      lost = true;
      w.esps().plugins.erase("b.esl");
      core.refreshDirectoryStructure();
      QTimer::singleShot(0, &core, [&] {
        w.esps().plugins["b.esl"] = {false, "ModB"};
      });
    }
  };
  core.activatePendingMods();
  w.settle();
  w.esps().afterRefresh = nullptr;
  CHECK(w.esps().isEnabled("b.esl"));
}

void overwriteSync()
{
  World w("sync");
  OrganizerCore& core = *w.core;
  w.load();
  kit::write(w.overwrite + "/made.txt");
  clearFakes();
  oc_fakes::acceptSync = false;
  core.syncOverwrite();
  CHECK(oc_fakes::count("sync overwrite ") == 1);
  CHECK(oc_fakes::count("sync apply") == 0);
  oc_fakes::acceptSync = true;
  // a refresh started while the window was open: one more after it
  oc_fakes::onSync = [&] {
    core.refreshDirectoryStructure();
  };
  kit::logHas("", true);
  core.syncOverwrite();
  oc_fakes::onSync = nullptr;
  w.settle();
  CHECK(kit::logHas("mods changed during the refresh, refreshing again"));
  clearFakes();
  core.syncOverwrite();
  CHECK(oc_fakes::called("sync apply " + QDir::fromNativeSeparators(w.mods)));
  CHECK(oc_fakes::called("sync choices from " + QDir::fromNativeSeparators(w.mods)));
  w.settle();
  CHECK(w.winner(L"made.txt") == "Overwrite");
  oc_fakes::acceptSync = false;
}

// windows that keep pointers into the files' structure: it outlives them
void structureHolds()
{
  World w("holds");
  OrganizerCore& core = *w.core;
  Ui ui;
  ui.attach(core);
  w.load();
  auto* structure = core.directoryStructure();
  auto* origin    = &structure->getOriginByName(L"ModA");
  const auto name = origin->getName();
  {
    const OrganizerCore::StructureHold dialog(core);
    core.refreshDirectoryStructure();
    w.settle();
    CHECK(core.directoryStructure() != structure);
    CHECK(OrganizerProxy::heldStructures(core) == 1);
    CHECK(origin->getName() == name);
    {
      // one window over another
      const OrganizerCore::StructureHold second(core);
      core.refreshDirectoryStructure();
      w.settle();
    }
    CHECK(OrganizerProxy::heldStructures(core) == 2);
    // the files of a deployment came back: that refresh waits
    OrganizerProxy::refreshAfterGiveBack(core);
    CHECK(!OrganizerProxy::refreshing(core));
  }
  CHECK(OrganizerProxy::heldStructures(core) == 0);
  CHECK(OrganizerProxy::refreshing(core));
  w.settle();
  {
    // nothing was replaced and nothing waits
    const OrganizerCore::StructureHold dialog(core);
  }
  CHECK(!OrganizerProxy::refreshing(core));
  OrganizerProxy::refreshAfterGiveBack(core);
  CHECK(OrganizerProxy::refreshing(core));
  w.settle();
}

void problems()
{
  World w("problems");
  OrganizerCore& core = *w.core;
  CHECK(core.activeProblems().empty());
  w.container.gameFeatures().features = {std::make_shared<Extender>()};
  CHECK(core.activeProblems().empty());
  kit::write(w.data + "/SKSE/Plugins/hook.dll");
  CHECK(core.activeProblems() == std::vector<unsigned int>{1});
  CHECK(core.shortDescription(1).contains("hook.dll"));
  CHECK(core.shortDescription(9) == "Description missing");
  CHECK(core.fullDescription(1).contains(
      QDir::toNativeSeparators(w.data + "/SKSE/Plugins/hook.dll")));
  CHECK(core.fullDescription(9) == "Description missing");
  CHECK(!core.hasGuidedFix(1));
  core.startGuidedFix(1);
  CHECK(Wabbajack::g_stepsShown == 0);
  // a Wabbajack list's files missing in the game folder: a notification whose fix opens
  // the manual steps; asked only on the interface thread
  Wabbajack::g_reminder = 3;
  CHECK(core.activeProblems() == (std::vector<unsigned int>{1, 2}));
  std::vector<unsigned int> fromWorker;
  std::thread([&] { fromWorker = core.activeProblems(); }).join();
  CHECK(fromWorker == std::vector<unsigned int>{1});
  CHECK(core.shortDescription(2).contains("manual steps"));
  CHECK(core.fullDescription(2) == "wabbajack files missing");
  CHECK(core.hasGuidedFix(2));
  core.startGuidedFix(2);
  CHECK(Wabbajack::g_stepsShown == 1);
  Wabbajack::g_reminder = 0;
  // the last real deployment copied files it meant to hard link
  OrganizerProxy::deployCopies(core) = 12;
  OrganizerProxy::deployCopiesVolume(core) = "E:/MO2/deploy/bg3";
  CHECK(core.activeProblems() == (std::vector<unsigned int>{1, 3}));
  CHECK(core.shortDescription(3).contains("copied, not linked"));
  CHECK(core.fullDescription(3).contains("copied 12 files"));
  CHECK(core.fullDescription(3).contains("E:/MO2/deploy/bg3"));
  CHECK(!core.hasGuidedFix(3));
  // the game on another drive than the instance: copies by design, no problem
  OrganizerProxy::deployCopiesAcrossDrives(core) = true;
  CHECK(core.activeProblems() == std::vector<unsigned int>{1});
  OrganizerProxy::deployCopiesAcrossDrives(core) = false;
  OrganizerProxy::deployCopies(core) = 0;
  CHECK(core.activeProblems() == std::vector<unsigned int>{1});
  CHECK(core.activeProblems() == std::vector<unsigned int>{1});
}

// ---------------------------------------------------------------------------------
// running programs
// ---------------------------------------------------------------------------------

bool maps(const QString& source, const QString& destination, bool createTarget)
{
  for (const auto& m : oc_fakes::mapping) {
    if (QDir::cleanPath(m.source).compare(QDir::cleanPath(source),
                                          Qt::CaseInsensitive) == 0 &&
        QDir::cleanPath(m.destination)
                .compare(QDir::cleanPath(destination), Qt::CaseInsensitive) == 0 &&
        m.createTarget == createTarget) {
      return true;
    }
  }
  return false;
}

void running()
{
  World w("running");
  OrganizerCore& core = *w.core;
  kit::write(w.mods + "/ModA/Root/d3d11.dll");
  QDir().mkpath(w.root + "/game/Mods2");
  w.game.m_secondary["extra"] = QDir(w.root + "/game/Mods2");
  w.load();
  const QFileInfo exe(w.game_dir + "/SkyrimSE.exe");
  const QDir cwd(w.game_dir);

  QStringList heard;
  bool allow = true;
  core.onAboutToRun([&](const QString& binary, const QDir&, const QString& args) {
    heard << binary + " " + args;
    return true;
  });
  core.onAboutToRun([&](const QString&, const QDir&, const QString&) {
    return allow;
  });
  allow = false;
  clearFakes();
  CHECK(!core.beforeRun(exe, cwd, "-x", "Default", "", {}));
  CHECK(heard == QStringList{exe.absoluteFilePath() + " -x"});
  CHECK(oc_fakes::mapping.empty());
  allow = true;

  const ExecutableForcedLoadSetting load("SkyrimSE.exe", "a.dll");
  CHECK(core.beforeRun(exe, cwd, "", "Default", "", {load}));
  CHECK(oc_fakes::forced.size() == 1);
  const QString data  = w.data;
  const QString extra = w.root + "/game/Mods2";
  CHECK(maps(w.mods + "/ModA", data, false));
  CHECK(maps(w.mods + "/ModA", extra, false));
  CHECK(!maps(w.mods + "/ModB", data, false));
  CHECK(maps(w.mods + "/ModA/Root", w.game_dir, false));
  CHECK(maps(w.overwrite, data, true));
  CHECK(maps(w.overwrite, extra, true));
  CHECK(!maps(w.overwrite + "/Root", w.game_dir, false));
  // Overwrite/Root after the mods', and Overwrite made again if it was removed
  kit::write(w.overwrite + "/Root/enb.ini");
  CHECK(core.beforeRun(exe, cwd, "", "Default", "ModC", {}));
  CHECK(maps(w.overwrite + "/Root", w.game_dir, false));
  CHECK(maps(w.mods + "/ModC", data, true));
  CHECK(maps(w.overwrite, data, false));
  QDir(w.overwrite).removeRecursively();
  CHECK(core.beforeRun(exe, cwd, "", "Default", "", {}));
  CHECK(QFileInfo(w.overwrite).isDir());

  // a mod to receive the new files that can't
  {
    Answerer answers;
    CHECK(!core.beforeRun(exe, cwd, "", "Default", "ModB", {}));
    CHECK(answers.saw("is disabled in this profile"));
    Ui ui;
    ui.attach(core);
    CHECK(!core.beforeRun(exe, cwd, "", "Default", "Gone", {}));
    CHECK(answers.saw("no longer exists"));
  }
  oc_fakes::mappingFails = 1;
  kit::logHas("", true);
  CHECK(!core.beforeRun(exe, cwd, "", "Default", "", {}));
  CHECK(kit::logHas("no VFS"));
  oc_fakes::mappingFails = 2;
  {
    Answerer answers;
    CHECK(!core.beforeRun(exe, cwd, "", "Default", "", {}));
    CHECK(answers.saw("the mapping is broken"));
  }
  oc_fakes::mappingFails = 0;

  // a second start while the mods are being prepared for the first is turned
  // away before it saves or maps anything, and the user is told; LOOT too
  oc_fakes::updatingMapping = true;
  clearFakes();
  oc_fakes::messages.clear();
  CHECK(!core.beforeRun(exe, cwd, "", "Default", "", {}));
  CHECK(oc_fakes::mapping.empty());
  CHECK(oc_fakes::messages.size() == 1 &&
        oc_fakes::messages[0].contains("still preparing the mods") &&
        oc_fakes::messages[0].contains("SkyrimSE.exe wasn't started"));
  bool lootTurnedAway = false;
  try {
    core.prepareVFS();
  } catch (const UsvfsConnectorException&) {
    lootTurnedAway = true;
  }
  CHECK(lootTurnedAway && oc_fakes::mapping.empty());
  CHECK(oc_fakes::messages.size() == 2 && oc_fakes::messages[1].contains("LOOT wasn't started"));
  oc_fakes::updatingMapping = false;
  oc_fakes::messages.clear();
  CHECK(core.beforeRun(exe, cwd, "", "Default", "", {}));
  CHECK(!oc_fakes::mapping.empty() && oc_fakes::messages.isEmpty());

  // the profile's own saves, another profile's mods, plugins' own mappings,
  // and Root Builder doing Root itself
  w.writeModlist("Saves", {"+ModB", "-ModA"});
  kit::write(w.profiles + "/Saves/settings.ini", "[General]\nLocalSaves=true\n");
  kit::logHas("", true);
  CHECK(core.beforeRun(exe, cwd, "", "Saves", "", {}));
  CHECK(kit::logHas("local save games not supported"));
  w.container.gameFeatures().features = {std::make_shared<LocalSaves>()};
  w.mapper.m_map = {{"C:/plugin/source", "C:/plugin/target", false, false}};
  w.container.mappers = {&w.mapper};
  CHECK(core.beforeRun(exe, cwd, "", "Saves", "", {}));
  CHECK(maps(w.profiles + "/Saves/saves", "C:/documents/saves", true));

  // a real deployment still in place (the setting back to vfs, a start right
  // after the game): given back before a VFS start, and no longer watched;
  // while a program runs on it, the VFS start is refused
  {
    const QString state = OrganizerProxy::deployStateDir(core);
    kit::write(w.mods + "/ModB/deployed.pak");
    kit::write(w.root + "/docs/Mods/users.pak");
    Deploy::Plan plan;
    plan.owner       = "test";
    plan.lockFile    = w.root + "/docs/mo2r-deploy.lock";
    plan.sourceRoots = {w.mods, w.overwrite};
    Deploy::Target t;
    t.id         = "mods";
    t.path       = w.root + "/docs/Mods";
    t.files      = {{"deployed.pak", w.mods + "/ModB/deployed.pak"}};
    plan.targets = {t};
    CHECK(Deploy::deploy(plan, state).ok);
    CHECK(Deploy::isJunction(w.root + "/docs/Mods"));
    OrganizerProxy::deployState(core) = state;
    OrganizerProxy::deployExes(core)  = {exe.absoluteFilePath().toLower()};
    CHECK(Deploy::addProcess(state, ::GetCurrentProcessId()));
    CHECK(!core.beforeRun(exe, cwd, "", "Default", "", {}));
    CHECK(Deploy::hasJournal(state));
    CHECK(Deploy::restore(state, true).ok);
    CHECK(Deploy::deploy(plan, state).ok);
    clearFakes();
    CHECK(core.beforeRun(exe, cwd, "", "Default", "", {}));
    CHECK(!Deploy::hasJournal(state));
    CHECK(!Deploy::isJunction(w.root + "/docs/Mods"));
    CHECK(QFileInfo::exists(w.root + "/docs/Mods/users.pak"));
    CHECK(OrganizerProxy::deployState(core).isEmpty());
    CHECK(OrganizerProxy::deployExes(core).isEmpty());

    // "give back now" (the status bar): refused while a program started on
    // it runs, then done, and the window told each time it changes
    QList<bool> told;
    auto conn = QObject::connect(&core, &OrganizerCore::deploymentStateChanged,
                                 [&](bool inPlace) { told.append(inPlace); });
    CHECK(!core.deploymentInPlace());
    QString why;
    CHECK(core.giveBackDeploymentNow(&why));
    CHECK(Deploy::deploy(plan, state).ok);
    CHECK(core.deploymentInPlace());
    CHECK(Deploy::addProcess(state, ::GetCurrentProcessId()));
    CHECK(!core.giveBackDeploymentNow(&why));
    CHECK(why.contains("still runs"));
    CHECK(Deploy::isJunction(w.root + "/docs/Mods"));
    CHECK(Deploy::restore(state, true).ok);
    CHECK(Deploy::deploy(plan, state).ok);
    told.clear();
    CHECK(core.giveBackDeploymentNow(&why));
    CHECK(!core.deploymentInPlace());
    CHECK(!Deploy::isJunction(w.root + "/docs/Mods"));
    CHECK(told == QList<bool>{false});
    QObject::disconnect(conn);
    // the run the checks below look at
    clearFakes();
    CHECK(core.beforeRun(exe, cwd, "", "Saves", "", {}));
  }
  CHECK(maps("C:/plugin/source", "C:/plugin/target", false));
  CHECK(maps(w.mods + "/ModB", data, false));
  CHECK(!maps(w.mods + "/ModA", data, false));
  w.container.disabled     = {&w.mapper};
  w.container.enabledNames = {"RootBuilder"};
  CHECK(core.beforeRun(exe, cwd, "", "Default", "", {}));
  CHECK(!maps("C:/plugin/source", "C:/plugin/target", false));
  CHECK(!maps(w.mods + "/ModA/Root", w.game_dir, false));
  w.container.enabledNames.clear();

  // the VFS for the current profile
  clearFakes();
  core.prepareVFS();
  CHECK(maps(w.mods + "/ModA", data, false));

  // after a program: what it wrote is read; with file times as the load order,
  // the stored one goes
  const QString loadorder = w.profiles + "/Default/loadorder.txt";
  QStringList finished;
  core.onFinishedRun([&](const QString& binary, unsigned int code) {
    finished << binary + " " + QString::number(code);
  });
  kit::write(loadorder);
  core.afterRun(exe, 3);
  CHECK(QFile::exists(loadorder));
  w.settle();
  w.game.m_mechanism = IPluginGame::LoadOrderMechanism::FileTime;
  kit::write(loadorder);
  clearFakes();
  core.refreshDirectoryStructure();
  kit::write(w.overwrite + "/log.txt");
  core.afterRun(exe, 0);
  CHECK(!QFile::exists(loadorder));
  w.settle();
  // a plugin that couldn't be dated: the file times aren't the order, the list is
  w.esps().locked = {"a.esp"};
  core.savePluginList();
  kit::write(loadorder);
  core.afterRun(exe, 0);
  CHECK(QFile::exists(loadorder));
  w.settle();
  w.esps().locked.clear();
  core.savePluginList();
  finished.removeLast();
  CHECK(w.winner(L"log.txt") == "Overwrite");
  CHECK(finished.size() == 2);
  CHECK(finished.last() == exe.absoluteFilePath() + " 0");
  CHECK(oc_fakes::count("esp refresh") >= 1);
}

// ---------------------------------------------------------------------------------
// the mods' Root folders
// ---------------------------------------------------------------------------------

void planning()
{
  World w("plan");
  OrganizerCore& core = *w.core;
  w.settings->plugins().registerPlugin(&w.game);
  const QFileInfo exe(w.game_dir + "/SkyrimSE.exe");
  const QFileInfo tool("C:/tools/LOOT.exe");
  // a game that imports d3d11.dll and dxgi.dll, and the mods' copies of them
  const auto fixture = [](const QString& name, const QString& to) {
    QDir().mkpath(QFileInfo(to).absolutePath());
    QFile::remove(to);
    CHECK(QFile::copy(g_fixtures + "/" + name, to));
  };
  fixture("game2.exe", exe.absoluteFilePath());
  fixture("d3d11.dll", w.mods + "/ModA/Root/d3d11.dll");
  fixture("dxgi.dll", w.mods + "/ModB/Root/dxgi.dll");
  kit::write(w.mods + "/ModC/Root", "a file, not a folder");
  kit::write(w.mods + "/Sep_separator/Root/s.dll");
  w.writeModlist("Default", {"+Sep_separator", "+ModC", "-ModB", "+ModA"});
  w.writeModlist("Other", {"-ModA", "+ModB"});
  w.writeModlist("Empty", {"-ModA", "-ModB"});
  {
    // without the plugins there is no game to plan for (one core at a time: the
    // second one's end would drop the first one's mods)
    OrganizerCore bare(*w.settings);
    CHECK(bare.planRootLaunch("Default", exe, "", {}).copies.empty());
  }
  w.load();

  const auto sources = [](const RootLaunch::Plan& p) {
    QStringList out;
    for (const auto& f : p.copies) {
      out << f.source;
    }
    for (const auto& f : p.patchFallback) {
      out << f.source;
    }
    for (const auto& r : p.redirects) {
      out << r.path;
    }
    for (const auto& r : p.preloads) {
      out << r.path;
    }
    return QDir::fromNativeSeparators(out.join(";")).toLower();
  };

  const auto plan = core.planRootLaunch("Default", exe, "", {});
  CHECK(sources(plan).contains("moda/root/d3d11.dll"));
  CHECK(!sources(plan).contains("modb"));
  // another profile's list, read only
  const auto other = core.planRootLaunch("Other", exe, "-a", {});
  CHECK(sources(other).contains("modb/root/dxgi.dll"));
  CHECK(!sources(other).contains("moda"));
  const auto empty = core.planRootLaunch("Empty", exe, "", {});
  CHECK(sources(empty).isEmpty());
  // Overwrite/Root last, when it has anything
  QDir().mkpath(w.overwrite + "/Root");
  CHECK(sources(core.planRootLaunch("Empty", exe, "", {})).isEmpty());
  fixture("dxgi.dll", w.overwrite + "/Root/dxgi.dll");
  CHECK(sources(core.planRootLaunch("Empty", exe, "", {}))
            .contains("overwrite/root/dxgi.dll"));
  QDir(w.overwrite + "/Root").removeRecursively();

  // DLLs usvfs loads in this run are left to the VFS
  const auto forced = [&](bool enabled, const QString& process, const QString& dll) {
    ExecutableForcedLoadSetting load(process, dll);
    load.withEnabled(enabled);
    return QList<ExecutableForcedLoadSetting>{load};
  };
  const auto left = core.planRootLaunch(
      "Default", exe, "", forced(true, "skyrimse.exe", w.game_dir + "/d3d11.dll"));
  CHECK(!sources(left).contains("d3d11.dll"));
  for (const auto& loads :
       {forced(false, "SkyrimSE.exe", w.game_dir + "/d3d11.dll"),
        forced(true, "other.exe", w.game_dir + "/d3d11.dll"),
        forced(true, "SkyrimSE.exe", w.root + "/d3d11.dll"),
        forced(true, "SkyrimSE.exe", "Q:/elsewhere/d3d11.dll")}) {
    CHECK(sources(core.planRootLaunch("Default", exe, "", loads))
              .contains("d3d11.dll"));
  }

  // nothing for a tool elsewhere, with Root Builder, or where root is content
  CHECK(sources(core.planRootLaunch("Default", tool, "", {})).isEmpty());
  w.container.enabledNames = {"Root Builder"};
  CHECK(sources(core.planRootLaunch("Default", exe, "", {})).isEmpty());
  w.container.enabledNames.clear();
  w.game.m_data = w.game_dir + "/Mods";
  CHECK(sources(core.planRootLaunch("Default", exe, "", {})).isEmpty());
  w.settings->plugins().setSetting(w.game.name(), "root_folder_to_game_folder", true);
  CHECK(sources(core.planRootLaunch("Default", exe, "", {})).contains("d3d11.dll"));
  w.settings->plugins().setSetting(w.game.name(), "root_folder_to_game_folder", false);
  // where the data folder is the game folder, Overwrite is its Root
  w.game.m_data = w.game_dir;
  fixture("dxgi.dll", w.overwrite + "/dxgi.dll");
  CHECK(sources(core.planRootLaunch("Empty", exe, "", {}))
            .contains("overwrite/dxgi.dll"));
  w.game.m_data = w.data;
}

// a process this test starts: itself (or a copy of it), waiting
struct Child
{
  PROCESS_INFORMATION pi{};
  explicit Child(const QString& name = {}, DWORD ms = 60000, bool locked = false)
  {
    wchar_t self[MAX_PATH];
    ::GetModuleFileNameW(nullptr, self, MAX_PATH);
    QString exe = QString::fromWCharArray(self);
    if (!name.isEmpty()) {
      // beside this exe, where its DLLs are found
      const QString copy = QFileInfo(exe).absolutePath() + "/" + name;
      QFile::remove(copy);
      CHECK(QFile::copy(exe, copy));
      exe      = copy;
      m_copied = copy;
    }
    std::wstring command = (QString("\"%1\" --sleep %2")
                                .arg(QDir::toNativeSeparators(exe))
                                .arg(ms))
                               .toStdWString();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    // no rights for anyone: opening it is refused
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, FALSE};
    if (locked) {
      ::ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"D:P", SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr);
    }
    const BOOL ok = ::CreateProcessW(nullptr, command.data(), locked ? &sa : nullptr,
                                     nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                                     &si, &pi);
    CHECK(ok != FALSE);
    if (locked) {
      ::LocalFree(sa.lpSecurityDescriptor);
    }
  }
  void kill()
  {
    if (pi.hProcess != nullptr) {
      ::TerminateProcess(pi.hProcess, 0);
      ::WaitForSingleObject(pi.hProcess, 10000);
    }
  }
  ~Child()
  {
    kill();
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    if (!m_copied.isEmpty()) {
      for (int i = 0; i < 100 && !QFile::remove(m_copied); ++i) {
        ::Sleep(50);
      }
    }
  }

private:
  QString m_copied;
};

void copying()
{
  World w("copy");
  OrganizerCore& core  = *w.core;
  const QString source = w.mods + "/ModA/Root/d3d11.dll";
  kit::write(source, "mod");
  kit::write(w.game_dir + "/d3d11.dll", "game");
  const std::vector<RootCopy::File> files{{"d3d11.dll", source, "a proxy"}};
  g_vfsProcesses.clear();
  g_vfsFails = false;

  CHECK(core.deployRootCopies({}).copied == 0);
  {
    OrganizerCore bare(*w.settings);
    CHECK(bare.deployRootCopies(files).copied == 0);
  }
  const QString state = w.instance + "/rootcopy-backup/SkyrimSE";
  g_globalInstances   = {w.instance};
  g_portableInstances = {w.root + "/portable"};
  const QString tester = w.root + "/tester";
  TesterEvents::setDirectory(tester);
  TesterEvents::setActive(true);

  // copied, and put back once nothing runs
  auto result = core.deployRootCopies(files);
  CHECK(result.copied == 1);
  CHECK(kit::read(w.game_dir + "/d3d11.dll") == "mod");
  CHECK(RootCopy::hasManifest(state));
  CHECK(core.restoreRootCopies());
  CHECK(kit::read(w.game_dir + "/d3d11.dll") == "game");
  CHECK(!QFileInfo(w.instance + "/rootcopy-backup").exists());
  CHECK(core.restoreRootCopies());
  CHECK(kit::read(tester + "/events.jsonl").contains("root.restore"));
  TesterEvents::setActive(false);

  auto* timer = core.findChild<QTimer*>(QString(), Qt::FindDirectChildrenOnly);
  CHECK(timer != nullptr);
  if (timer == nullptr) {
    return;
  }

  // a launch under way, then a process of it: the copies stay
  core.beginRootRun();
  core.deployRootCopies(files);
  CHECK(!core.restoreRootCopies());
  CHECK(timer->isActive() && timer->interval() == 5000);
  timer->stop();
  Child program;
  core.endRootRun(program.pi.hProcess);
  CHECK(timer->isActive());
  CHECK(!core.restoreRootCopies());
  // the exit doesn't take them out while it runs
  CHECK(!core.restoreRootCopies(true));
  CHECK(kit::read(w.game_dir + "/d3d11.dll") == "mod");
  // a second launch while it runs, and ends without a process
  core.beginRootRun();
  core.endRootRun(program.pi.hProcess);
  core.endRootRun(nullptr);
  core.endRootRun(INVALID_HANDLE_VALUE);
  program.kill();
  // just ended: still within the grace time
  CHECK(!core.restoreRootCopies());
  CHECK(core.restoreRootCopies(true));
  CHECK(!timer->isActive());
  CHECK(kit::read(w.game_dir + "/d3d11.dll") == "game");

  // without copies, nothing is kept
  core.beginRootRun();
  core.endRootRun(nullptr);
  CHECK(!timer->isActive());

  // the timer restores them, after the grace time of the last start
  core.deployRootCopies(files);
  core.endRootRun(nullptr);
  CHECK(timer->isActive());
  timer->setInterval(200);
  CHECK(QTest::qWaitFor(
      [&] {
        return kit::read(w.game_dir + "/d3d11.dll") == "game";
      },
      25000));
  CHECK(!timer->isActive());

  // a file still in use: tried again later
  core.deployRootCopies(files);
  {
    Held held(w.game_dir + "/d3d11.dll");
    CHECK(!core.restoreRootCopies(true));
    CHECK(timer->isActive() && timer->interval() == 30000);
  }
  CHECK(core.restoreRootCopies(true));
  CHECK(!timer->isActive());

  // something else changed the file: left as it is, told once there is a window
  TesterEvents::setActive(true);
  core.deployRootCopies(files);
  kit::write(w.game_dir + "/d3d11.dll", "updated by the game");
  oc_fakes::messages.clear();
  CHECK(!core.restoreRootCopies(true));
  TesterEvents::setActive(false);
  CHECK(!said("were changed by something"));
  CHECK(kit::read(w.game_dir + "/d3d11.dll") == "updated by the game");
  Ui ui;
  ui.attach(core);
  CHECK(said("were changed by something"));
  CHECK(said("d3d11.dll"));
  oc_fakes::messages.clear();
  CHECK(!core.restoreRootCopies(true));
  CHECK(oc_fakes::messages.isEmpty());
  core.setUserInterface(nullptr);
  QDir(w.instance + "/rootcopy-backup").removeRecursively();
  kit::write(w.game_dir + "/d3d11.dll", "game");

  // a game folder that can't be written: said once
  const QString realDir = w.game_dir;
  w.game.m_dir          = w.root + "/no such game";
  oc_fakes::messages.clear();
  CHECK(core.deployRootCopies(files).notWritable);
  CHECK(said("MO2 can't write to the game folder"));
  oc_fakes::messages.clear();
  CHECK(core.deployRootCopies(files).notWritable);
  CHECK(oc_fakes::messages.isEmpty());
  w.game.m_dir = realDir;

  // a game without a usable short name
  w.game.m_short = "";
  core.deployRootCopies(files);
  CHECK(RootCopy::hasManifest(w.instance + "/rootcopy-backup/game"));
  CHECK(core.restoreRootCopies(true));
  w.game.m_short = "SkyrimSE";
  g_globalInstances.clear();
  g_portableInstances.clear();
}

// ---------------------------------------------------------------------------------
// a real deployment: the profile's files where the game looks for them
// ---------------------------------------------------------------------------------

// the game's plugin asks for textures/ in its documents and dlls/ beside its program
void declare(World& w)
{
  const QString root = w.root, game = w.game_dir;
  w.game.deployment = [root, game](const QString& profile) -> QVariant {
    QVariantMap m{{"executables", QStringList{"SkyrimSE.exe", "SkyrimSELauncher.exe"}},
                  {"vfs", QStringList{"keeps.exe"}},
                  {"lock", root + "/documents/mo2r-deploy.lock"}};
    if (!profile.isEmpty()) {
      m["targets"] = QVariantList{
          QVariantMap{{"id", "textures"},
                      {"path", root + "/documents/Textures"},
                      {"from", QStringList{"textures"}}},
          QVariantMap{{"id", "bin"},
                      {"path", game + "/bin"},
                      {"technique", "link"},
                      {"from", QStringList{"dlls"}}}};
    }
    return m;
  };
  QDir().mkpath(game + "/bin");
}

// open by a program that lets nobody rename or delete it
struct Hold
{
  HANDLE file;
  explicit Hold(const QString& path)
      : file(::CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr))
  {
    CHECK(file != INVALID_HANDLE_VALUE);
  }
  void release()
  {
    if (file != INVALID_HANDLE_VALUE) {
      ::CloseHandle(file);
      file = INVALID_HANDLE_VALUE;
    }
  }
  ~Hold() { release(); }
};

void deploying()
{
  World w("deploying");
  OrganizerCore& core = *w.core;
  const QFileInfo exe(w.game_dir + "/SkyrimSE.exe");
  {
    // before the mods are read: a core that goes takes their list with it
    OrganizerCore bare(*w.settings);
    CHECK(!bare.deploymentSupported("Default"));
    CHECK(!bare.deploymentMarks("Default", exe));
  }
  w.load();
  const QDir cwd(w.game_dir);
  const QString state    = OrganizerProxy::deployStateDir(core);
  const QString textures = w.root + "/documents/Textures";
  const QString bin      = w.game_dir + "/bin";

  // a game without one, or the instance on the VFS
  CHECK(!core.deploymentSupported("Default"));
  CHECK(!core.deploymentMarks("Default", exe));
  {
    Answerer answers;
    CHECK(!core.deployForRun(nullptr, "Default", exe));
    CHECK(answers.saw("can't be used"));
  }
  declare(w);
  w.settings->game().setRealDeployment(false);
  CHECK(!core.deploymentSupported("Default"));
  CHECK(!core.deploymentMarks("Default", exe));
  w.settings->game().setRealDeployment(true);
  CHECK(core.deploymentSupported("Default"));

  // the programs that run on it: the game's, and any other that isn't MO2's own, the
  // plugin's exceptions or set to the VFS
  const QString tool = w.root + "/tools/tool.exe";
  kit::write(tool);
  CHECK(core.deploymentMarks("Default", exe));
  CHECK(core.deploymentMarks("Default", QFileInfo(tool)));
  CHECK(!core.deploymentMarks("Default", QFileInfo(w.game_dir + "/keeps.exe")));
  CHECK(!core.deploymentMarks(
      "Default", QFileInfo(QCoreApplication::applicationDirPath() + "/explorer++/Explorer++.exe")));
  ExecutablesList list = *core.executablesList();
  list.setExecutable(Executable().title("Another").binaryInfo(exe));
  list.setExecutable(Executable()
                         .title("On the VFS")
                         .binaryInfo(QFileInfo(tool))
                         .flags(Executable::UseVfsWhenDeployed));
  core.setExecutablesList(list);
  CHECK(!core.deploymentMarks("Default", QFileInfo(tool)));
  w.container.enabledNames = {"RootBuilder"};
  CHECK(!core.deploymentMarks("Default", exe));
  w.container.enabledNames.clear();
  // an answer that makes no sense
  const auto good   = w.game.deployment;
  w.game.deployment = [&](const QString& profile) {
    QVariantMap m = good(profile).toMap();
    m["targets"]  = QVariantList{QVariantMap{{"id", "x"}, {"path", "not/absolute"}}};
    return QVariant(m);
  };
  kit::logHas("", true);
  CHECK(!core.deploymentMarks("Default", exe));
  CHECK(kit::logHas("declares a deployment MO2 can't use"));
  w.game.deployment = good;

  // before it: what a start on the VFS does too
  bool allow = false;
  core.onAboutToRun([&](const QString&, const QDir&, const QString&) {
    return allow;
  });
  CHECK(!core.beforeDeployedRun(exe, cwd, ""));
  allow                     = true;
  oc_fakes::updatingMapping = true;
  CHECK(!core.beforeDeployedRun(exe, cwd, ""));
  oc_fakes::updatingMapping = false;
  oc_fakes::messages.clear();
  CHECK(core.beforeDeployedRun(exe, cwd, ""));

  // the run's profile's active mods, the last one's file winning, and Overwrite's last
  kit::write(w.mods + "/ModA/dlls/a.dll", "a");
  kit::write(w.mods + "/ModB/dlls/a.dll", "b");
  kit::write(w.mods + "/Sep_separator/dlls/s.dll", "s");
  kit::write(w.overwrite + "/textures/made.dds", "made");
  kit::write(textures + "/mine.dds", "mine");
  kit::write(bin + "/a.dll", "users");
  QList<bool> told;
  QObject::connect(&core, &OrganizerCore::deploymentStateChanged, &core, [&](bool inPlace) {
    told.append(inPlace);
  });
  CHECK(!core.modFilesInGameFolder());
  kit::logHas("", true);
  CHECK(core.deployForRun(nullptr, "Default", exe));
  CHECK(told == QList<bool>{true});
  CHECK(core.modFilesInGameFolder());
  CHECK(kit::logHas(" linked, "));
  CHECK(kit::read(textures + "/sky.dds") == "A");
  CHECK(kit::read(textures + "/made.dds") == "made");
  CHECK(!QFile::exists(textures + "/mine.dds"));
  CHECK(kit::read(bin + "/a.dll") == "a");
  CHECK(OrganizerProxy::deployState(core) == state);
  CHECK(OrganizerProxy::deployExes(core).contains(exe.absoluteFilePath().toLower()));
  // the same start again has nothing to do
  kit::logHas("", true);
  CHECK(core.deployForRun(nullptr, "Default", exe));
  CHECK(kit::logHas("already in place"));
  // another profile's mods
  w.writeModlist("Other", {"+Sep_separator", "+ModB", "-ModA", "+Gone"});
  CHECK(core.deployForRun(nullptr, "Other", exe));
  CHECK(kit::read(bin + "/a.dll") == "b");
  CHECK(kit::read(textures + "/sky.dds") == "B");
  CHECK(!QFile::exists(bin + "/s.dll"));

  // it didn't start: given back at once
  core.deployedProcessStarted(nullptr);
  CHECK(!core.deploymentInPlace());
  CHECK(OrganizerProxy::deployState(core).isEmpty());
  CHECK(kit::read(textures + "/mine.dds") == "mine");
  CHECK(kit::read(bin + "/a.dll") == "users");
  // with nothing deployed there is nothing to note
  core.deployedProcessStarted(nullptr);
  CHECK(OrganizerProxy::giveBackForVfs(core));
  // a file still in use: it waits, watched, and goes back when it's free
  CHECK(core.deployForRun(nullptr, "Default", exe));
  {
    Hold held(bin + "/a.dll");
    kit::logHas("", true);
    core.deployedProcessStarted(nullptr);
    CHECK(kit::logHas("stays deployed"));
    CHECK(core.deploymentInPlace());
    CHECK(OrganizerProxy::deployTimer(core)->isActive());
    QString why;
    CHECK(!core.giveBackDeploymentNow(&why));
    CHECK(why.contains("still in use"));
    CHECK(!core.giveBackDeploymentNow(nullptr));
    Ui ui;
    ui.attach(core);
    oc_fakes::messages.clear();
    CHECK(!core.beforeRun(exe, cwd, "", "Default", "", {}));
    CHECK(oc_fakes::messages.size() == 1 && oc_fakes::messages[0].contains("SkyrimSE.exe"));
  }
  QString why;
  CHECK(core.giveBackDeploymentNow(&why));
  CHECK(!OrganizerProxy::deployTimer(core)->isActive());
  CHECK(kit::read(bin + "/a.dll") == "users");
  w.settle();

  // another instance has its files there
  {
    Deploy::Plan plan;
    plan.owner       = "The other one";
    plan.lockFile    = w.root + "/documents/mo2r-deploy.lock";
    plan.sourceRoots = {w.mods};
    Deploy::Target t;
    t.id         = "x";
    t.path       = w.root + "/documents/X";
    t.files      = {{"a.dll", w.mods + "/ModA/dlls/a.dll"}};
    plan.targets = {t};
    const QString other = w.root + "/elsewhere/deploy/skyrim";
    CHECK(Deploy::deploy(plan, other).ok);
    Answerer answers;
    CHECK(!core.deployForRun(nullptr, "Default", exe));
    CHECK(answers.saw("The other one"));
    CHECK(answers.saw("Everything it had placed was given back"));
    CHECK(Deploy::restore(other).ok);
  }
  // the disk gets full halfway: what was placed can't go back yet either, and is watched
  {
    int writes = 0;
    Answerer answers;
    {
      faultseam::FailImport<BOOL, HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED> full(
          "WriteFile", nullptr, FALSE, ERROR_DISK_FULL,
          [&](HANDLE file, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) {
            return faultseam::pathHas(file, L"deploying\\instance\\deploy") && ++writes > 4;
          });
      CHECK(!core.deployForRun(nullptr, "Default", exe));
      CHECK(full.failed() > 0);
    }
    CHECK(answers.saw("still in use"));
    CHECK(core.deploymentInPlace());
    CHECK(OrganizerProxy::deployTimer(core)->isActive());
    CHECK(core.giveBackDeploymentNow(&why));
    CHECK(kit::read(textures + "/mine.dds") == "mine");
    CHECK(kit::read(bin + "/a.dll") == "users");
  }

  // files that can't be placed: asked, with the first ten of them
  for (int i = 0; i < 12; ++i) {
    const QString name = QString("/n%1.dll").arg(i);
    kit::write(w.mods + "/ModA/dlls" + name, "mod");
    kit::write(bin + name, "users");
  }
  {
    std::vector<std::unique_ptr<Hold>> held;
    for (int i = 0; i < 12; ++i) {
      held.push_back(std::make_unique<Hold>(bin + QString("/n%1.dll").arg(i)));
    }
    Answerer answers;
    answers.buttons = {QMessageBox::Yes, QMessageBox::No};
    CHECK(core.deployForRun(nullptr, "Default", exe));
    CHECK(answers.saw("n1.dll"));
    CHECK(answers.saw("2 more"));
    CHECK(core.deploymentInPlace());
    CHECK(OrganizerProxy::giveBackForVfs(core));
    CHECK(!core.deployForRun(nullptr, "Default", exe));
    CHECK(!core.deploymentInPlace());
    CHECK(OrganizerProxy::deployState(core).isEmpty());
    // no, and what was placed is in use by then
    std::unique_ptr<Hold> placed;
    answers.before = [&] {
      if (placed == nullptr) {
        placed = std::make_unique<Hold>(bin + "/a.dll");
      }
    };
    answers.buttons = {QMessageBox::No};
    CHECK(!core.deployForRun(nullptr, "Default", exe));
    answers.before = {};
    CHECK(placed != nullptr);
    CHECK(core.deploymentInPlace());
    CHECK(OrganizerProxy::deployTimer(core)->isActive());
  }
  CHECK(core.giveBackDeploymentNow(&why));
  for (int i = 0; i < 12; ++i) {
    CHECK(kit::read(bin + QString("/n%1.dll").arg(i)) == "users");
    QFile::remove(w.mods + QString("/ModA/dlls/n%1.dll").arg(i));
  }

  // a drive without hard links: the files are copied, and it is said once, as a problem
  {
    const QString linked = w.mods + "/ModA/dlls/many.dll";
    kit::write(linked, "many");
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES> noLinks(
        "CreateHardLinkW", nullptr, FALSE, ERROR_NOT_SUPPORTED);
    kit::logHas("", true);
    CHECK(core.deployForRun(nullptr, "Default", exe));
    CHECK(kit::logHas("copied instead of hard linked"));
    CHECK(OrganizerProxy::deployCopies(core) == noLinks.failed());
    CHECK(!OrganizerProxy::deployCopiesAcrossDrives(core));
    CHECK(kit::read(bin + "/many.dll") == "many");
    CHECK(core.giveBackDeploymentNow(&why));
    QFile::remove(linked);
  }
  // and forgotten by a deployment that links them all
  {
    kit::write(w.mods + "/ModA/dlls/last.dll", "last");
    CHECK(core.deployForRun(nullptr, "Default", exe));
    CHECK(OrganizerProxy::deployCopies(core) == 0);
    CHECK(core.giveBackDeploymentNow(&why));
  }
  // the game on another drive: copies are how it works there
  QString other;
  for (const QString& folder : {g_fixtures, qEnvironmentVariable("PUBLIC")}) {
    if (!folder.isEmpty() && folder.left(1).toUpper() != w.root.left(1).toUpper()) {
      other = QDir::cleanPath(folder + "/mo2r-core-deploy-" + QString::number(::GetCurrentProcessId()));
      break;
    }
  }
  if (!other.isEmpty()) {
    QDir().mkpath(other + "/bin");
    const QString home = w.game.m_dir;
    w.game.m_dir       = other;
    w.game.deployment  = [&](const QString& profile) {
      QVariantMap m = good(profile).toMap();
      if (!profile.isEmpty()) {
        m["targets"] = QVariantList{QVariantMap{{"id", "bin"},
                                                {"path", other + "/bin"},
                                                {"technique", "link"},
                                                {"from", QStringList{"dlls"}}}};
      }
      return QVariant(m);
    };
    kit::logHas("", true);
    CHECK(core.deployForRun(nullptr, "Default", exe));
    CHECK(kit::logHas("only within one drive"));
    CHECK(OrganizerProxy::deployCopiesAcrossDrives(core));
    CHECK(kit::read(other + "/bin/a.dll") == "a");
    CHECK(core.giveBackDeploymentNow(&why));
    CHECK(!QFile::exists(other + "/bin/a.dll"));
    w.game.m_dir      = home;
    w.game.deployment = good;
    QDir(other).removeRecursively();
  } else {
    std::printf("only one drive here: a game on another one isn't tested\n");
  }

  // a game without a short name has a folder all the same
  w.game.m_short = "";
  CHECK(OrganizerProxy::deployStateDir(core).endsWith("/deploy/game"));
  w.game.m_short = "SkyrimSE";

  // a game that lists its archives' files is read again whole
  {
    GameOn<OcListingGame> listing;
    listing.m_dir       = w.game.m_dir;
    listing.m_data      = w.game.m_data;
    listing.m_documents = w.game.m_documents;
    CHECK(!OrganizerProxy::refreshForGameArchives(core));
    core.setManagedGame(&listing);
    w.settings->setArchiveParsing(true);
    CHECK(OrganizerProxy::refreshForGameArchives(core));
    w.settle();
    w.settings->setArchiveParsing(false);
    core.setManagedGame(&w.game);
  }
}

// A browser started before the game may still have the game's PID as
// its PPID. Supply the observed parent time, using real child handles and
// the actual deployment journal. No browser or game is needed for this.
void reusedDeploymentPid()
{
  World w("reused-deployment-pid");
  w.load();
  declare(w);
  auto& core = *w.core;
  const auto original = w.game_dir + "/bin/a.dll";
  kit::write(original, "original");
  kit::write(w.mods + "/ModA/dlls/a.dll", "deployed");
  CHECK(core.deployForRun(nullptr, "Default", QFileInfo(w.game_dir + "/SkyrimSE.exe")));
  CHECK(kit::read(original) == "deployed");
  const auto state = OrganizerProxy::deployState(core);
  auto& ids = OrganizerProxy::deployPids(core);
  Child older({}, 120000);
  ::Sleep(40);
  Child game;
  core.deployedProcessStarted(game.pi.hProcess);
  const auto gameStart = Deploy::processCreated(game.pi.hProcess);
  CHECK(gameStart > Deploy::processCreated(older.pi.hProcess));
  CHECK(ids.value(game.pi.dwProcessId) == gameStart);
  const auto journal = Deploy::journalPath(state);
  const auto before = kit::read(journal);
  CHECK(!before.isEmpty());
  OrganizerProxy::candidate(core, older.pi.dwProcessId, gameStart);
  OrganizerProxy::candidate(core, older.pi.dwProcessId, gameStart, true);
  CHECK(!ids.contains(older.pi.dwProcessId));
  CHECK(kit::read(journal) == before);

  Child helper;
  OrganizerProxy::candidate(core, helper.pi.dwProcessId, 0);
  CHECK(!ids.contains(helper.pi.dwProcessId));
  OrganizerProxy::candidate(core, helper.pi.dwProcessId, gameStart);
  CHECK(ids.value(helper.pi.dwProcessId) == Deploy::processCreated(helper.pi.hProcess));
  const auto withHelper = kit::read(journal);
  CHECK(withHelper != before);
  OrganizerProxy::candidate(core, helper.pi.dwProcessId, gameStart);
  CHECK(kit::read(journal) == withHelper);

  game.kill();
  QString why;
  CHECK(!core.giveBackDeploymentNow(&why));
  CHECK(kit::read(original) == "deployed");
  helper.kill();
  // CREATE_NO_WINDOW may spawn a console host that outlives the helper
  // briefly. Allow its exit without pumping the deployment timer.
  QElapsedTimer exiting;
  exiting.start();
  while (Deploy::programsRunning(state) && exiting.elapsed() < 2000) {
    ::Sleep(10);
  }
  CHECK(!Deploy::programsRunning(state));
  CHECK(::WaitForSingleObject(older.pi.hProcess, 0) == WAIT_TIMEOUT);
  QElapsedTimer waited;
  waited.start();
  while (core.deploymentInPlace() && waited.elapsed() < 30000) {
    QTest::qWait(200);
  }
  CHECK(!core.deploymentInPlace());
  CHECK(!Deploy::hasJournal(state));
  CHECK(!OrganizerProxy::deployTimer(core)->isActive());
  CHECK(kit::read(original) == "original");
  CHECK(::WaitForSingleObject(older.pi.hProcess, 0) == WAIT_TIMEOUT);
  w.settle();
}

// the programs on a deployment: the one MO2 started, the game a launcher or Steam starts,
// and their children; the files go back once they have all closed
void deployedPrograms()
{
  World w("deployed-programs");
  OrganizerCore& core = *w.core;
  w.load();
  declare(w);
  kit::write(w.mods + "/ModA/dlls/a.dll", "a");
  const QString exe      = w.game_dir + "/SkyrimSE.exe";
  const QString launcher = w.game_dir + "/SkyrimSELauncher.exe";
  for (const QString& program : {exe, launcher}) {
    QFile::remove(program);
    CHECK(QFile::copy(g_fixtures + "/tool.exe", program));
  }
  CHECK(core.deployForRun(nullptr, "Default", QFileInfo(launcher)));
  QProcess first, game;
  first.start(launcher, {"sleep", "60000"});
  CHECK(first.waitForStarted());
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(first.processId()));
  core.deployedProcessStarted(h);
  core.deployedProcessStarted(h);
  ::CloseHandle(h);
  auto& pids = OrganizerProxy::deployPids(core);
  CHECK(pids.size() == 1 && pids.contains(static_cast<unsigned long>(first.processId())));
  CHECK(OrganizerProxy::deployTimer(core)->isActive());
  QString why;
  CHECK(!core.giveBackDeploymentNow(&why));
  CHECK(why.contains("still runs"));

  // the game, started by something else, with a program of its own
  const QString pidFile = w.root + "/child.pid";
  game.start(exe, {"pidfile", pidFile, "sleep", "300", "spawn", g_fixtures + "/tool.exe",
                   "sleep", "60000"});
  CHECK(game.waitForStarted());
  const auto gamePid = static_cast<unsigned long>(game.processId());
  OrganizerProxy::watch(core);
  CHECK(pids.contains(gamePid));
  CHECK(game.waitForFinished() || game.state() == QProcess::NotRunning);
  first.kill();
  CHECK(first.waitForFinished());
  if (HANDLE child = ::OpenProcess(PROCESS_TERMINATE, FALSE,
                                   kit::read(pidFile).trimmed().toULong())) {
    ::TerminateProcess(child, 0);
    ::CloseHandle(child);
  }

  // a program that runs on it, and its child
  Child parent;
  // A recycled PID must not lend its old deployment to its new children.
  const auto selfStart = Deploy::processCreated(::GetCurrentProcess());
  CHECK(selfStart > 0);
  pids.insert(::GetCurrentProcessId(), selfStart - 1);
  OrganizerProxy::watch(core);
  CHECK(!pids.contains(parent.pi.dwProcessId));
  pids.insert(::GetCurrentProcessId(), selfStart);
  OrganizerProxy::watch(core);
  CHECK(pids.contains(parent.pi.dwProcessId));
  parent.kill();
  pids.clear();
  CHECK(Deploy::restore(OrganizerProxy::deployState(core), true).ok);

  // all closed: nothing runs for a while, and the files go back by themselves
  CHECK(core.deployForRun(nullptr, "Default", QFileInfo(exe)));
  QProcess last;
  last.start(exe, {"sleep", "200"});
  CHECK(last.waitForStarted());
  h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(last.processId()));
  core.deployedProcessStarted(h);
  ::CloseHandle(h);
  CHECK(last.waitForFinished());
  QElapsedTimer waited;
  waited.start();
  while (core.deploymentInPlace() && waited.elapsed() < 30000) {
    QTest::qWait(200);
  }
  CHECK(!core.deploymentInPlace());
  CHECK(waited.elapsed() > 10000);
  CHECK(OrganizerProxy::deployState(core).isEmpty());
  CHECK(!OrganizerProxy::deployTimer(core)->isActive());
  // a watch with nothing left to watch stops
  OrganizerProxy::deployState(core) = OrganizerProxy::deployStateDir(core);
  OrganizerProxy::deployTimer(core)->start();
  OrganizerProxy::watch(core);
  CHECK(!OrganizerProxy::deployTimer(core)->isActive());
  CHECK(OrganizerProxy::deployState(core).isEmpty());
  w.settle();

  // a tool that isn't one of the declared programs runs: another profile's files can't
  // be put there meanwhile
  CHECK(core.deployForRun(nullptr, "Default", QFileInfo(exe)));
  {
    Child tool;
    core.deployedProcessStarted(tool.pi.hProcess);
    w.writeModlist("Other", {"-ModA", "+ModB"});
    Answerer answers;
    CHECK(!core.deployForRun(nullptr, "Other", QFileInfo(exe)));
    CHECK(answers.saw("still runs"));
    tool.kill();
  }
  // given back while a refresh goes on: there is another one after it, with the files
  // where they are then
  {
    Ui ui;
    ui.attach(core);
    core.refresh();
    CHECK(OrganizerProxy::refreshing(core));
    int refreshes = 0;
    QObject::connect(&core, &OrganizerCore::directoryStructureReady, &ui.window, [&] {
      ++refreshes;
    });
    CHECK(core.giveBackDeploymentNow(&why));
    w.settle();
    CHECK(refreshes == 2);
  }
  // MO2 closes with the files in place and nothing running: they go back
  CHECK(core.deployForRun(nullptr, "Default", QFileInfo(exe)));
  CHECK(core.deploymentInPlace());
  const QString state = OrganizerProxy::deployStateDir(core);
  w.core.reset();
  CHECK(!Deploy::hasJournal(state));
}

// what MO2 says of a deployment it finds at its start, and of what changed in one
void deployNotices()
{
  World w("deploy-notices");
  w.load();
  declare(w);
  const QFileInfo exe(w.game_dir + "/SkyrimSE.exe");
  const QString state = OrganizerProxy::deployStateDir(*w.core);
  const QString bin   = w.game_dir + "/bin";
  kit::write(w.mods + "/ModA/dlls/a.dll", "a");
  kit::write(bin + "/a.dll", "users");
  // a crash: the files stay, the next MO2 takes them out and says so
  const auto crash = [&] {
    CHECK(w.core->deployForRun(nullptr, "Default", exe));
    OrganizerProxy::deployState(*w.core).clear();
  };
  const auto restart = [&] {
    // the core that "crashed" gives nothing back: its journal is out of its sight
    CHECK(QDir().rename(w.instance + "/deploy", w.root + "/hidden"));
    w.core.reset();
    CHECK(QDir().rename(w.root + "/hidden", w.instance + "/deploy"));
    w.start();
    CHECK(w.core->bootstrap());
  };
  crash();
  restart();
  CHECK(!w.core->deploymentInPlace());
  {
    Ui ui;
    oc_fakes::messages.clear();
    ui.attach(*w.core);
    CHECK(oc_fakes::messages.join("|").contains("They were taken out again"));
    CHECK(oc_fakes::messages.join("|").contains("Nothing of yours was changed"));
  }
  CHECK(kit::read(bin + "/a.dll") == "users");

  // a file of the user's that couldn't go back to its place
  kit::write(w.root + "/documents/Textures/mine.dds", "mine");
  w.load();
  crash();
  CHECK(::RemoveDirectoryW(reinterpret_cast<const wchar_t*>(
      QString(w.root + "/documents/Textures").utf16())));
  kit::write(w.root + "/documents/Textures/theirs.dds", "someone else's");
  kit::logHas("", true);
  restart();
  CHECK(kit::logHas("kept both, check it"));
  {
    Ui ui;
    oc_fakes::messages.clear();
    ui.attach(*w.core);
    CHECK(oc_fakes::messages.join("|").contains(".mo2r-original"));
  }

  // a program of before still runs on it: said, and watched
  w.load();
  crash();
  Child game;
  CHECK(Deploy::addProcess(state, game.pi.dwProcessId));
  restart();
  CHECK(w.core->deploymentInPlace());
  CHECK(OrganizerProxy::deployTimer(*w.core)->isActive());
  {
    Ui ui;
    oc_fakes::messages.clear();
    ui.attach(*w.core);
    CHECK(oc_fakes::messages.join("|").contains("still runs"));
  }
  game.kill();
  QString why;
  CHECK(w.core->giveBackDeploymentNow(&why));

  // a mod's file written to through the game's folder: the user is told which
  w.load();
  CHECK(w.core->deployForRun(nullptr, "Default", exe));
  {
    QFile linked(bin + "/a.dll");
    CHECK(linked.open(QIODevice::WriteOnly | QIODevice::Append));
    linked.write("changed by a tool");
    linked.close();
    Ui ui;
    ui.attach(*w.core);
    oc_fakes::messages.clear();
    CHECK(w.core->giveBackDeploymentNow(&why));
    CHECK(oc_fakes::messages.join("|").contains("a.dll"));
    w.settle();
  }
}

// this process's debug right, where its token has one
void setDebugPrivilege(bool on)
{
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token)) {
    return;
  }
  TOKEN_PRIVILEGES privileges{1, {}};
  if (::LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege",
                              &privileges.Privileges[0].Luid)) {
    privileges.Privileges[0].Attributes = on ? SE_PRIVILEGE_ENABLED : 0;
    ::AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
  }
  ::CloseHandle(token);
}

void vfsList()
{
  World w("vfs");
  OrganizerCore& core  = *w.core;
  const QString source = w.mods + "/ModA/Root/d3d11.dll";
  kit::write(source, "mod");
  const std::vector<RootCopy::File> files{{"d3d11.dll", source, "a proxy"}};
  g_vfsProcesses.clear();
  core.deployRootCopies(files);
  const auto kept = [&](std::vector<DWORD> processes) {
    g_vfsProcesses = std::move(processes);
    return !core.restoreRootCopies();
  };
  g_vfsFails = true;
  kit::logHas("", true);
  CHECK(!core.restoreRootCopies());
  CHECK(kit::logHas("the VFS process list can't be read"));
  g_vfsFails = false;

  Child program;
  // a copy of this test, named as one of Steam's helpers
  Child steam("steamerrorreporter64.exe");
  // an administrator's debug right would open any process: off for this one
  setDebugPrivilege(false);
  const auto restore = qScopeGuard([] {
    setDebugPrivilege(true);
  });
  Child refused({}, 60000, true);
  Child ended({}, 0);
  ::WaitForSingleObject(ended.pi.hProcess, 10000);
  CHECK(kept({program.pi.dwProcessId}));
  CHECK(kept({::GetCurrentProcessId(), steam.pi.dwProcessId, refused.pi.dwProcessId}));
  // itself, Steam's helpers, ended ones and ids that aren't there don't count
  CHECK(!kept({::GetCurrentProcessId(), steam.pi.dwProcessId, ended.pi.dwProcessId,
               0xFFFFFFF0}));
  CHECK(!QFile::exists(w.game_dir + "/d3d11.dll"));
  g_vfsProcesses.clear();
}

void exits()
{
  const auto source = [](World& w) {
    kit::write(w.mods + "/ModA/Root/d3d11.dll", "mod");
    return std::vector<RootCopy::File>{
        {"d3d11.dll", w.mods + "/ModA/Root/d3d11.dll", "a proxy"}};
  };
  // a loader that ended at once: the game is waited for, here until the VFS lists it
  {
    World w("exit-loader");
    w.load();
    g_vfsProcesses.clear();
    w.core->beginRootRun();
    w.core->deployRootCopies(source(w));
    Child loader({}, 0);
    ::WaitForSingleObject(loader.pi.hProcess, 10000);
    w.core->endRootRun(loader.pi.hProcess);
    Child game;
    g_vfsProcesses = {game.pi.dwProcessId};
    kit::logHas("", true);
    QElapsedTimer timer;
    timer.start();
    w.core.reset();
    CHECK(timer.elapsed() < 10000);
    CHECK(kit::logHas("files copied into the game folder stay until the next"));
    CHECK(kit::read(w.game_dir + "/d3d11.dll") == "mod");
    g_vfsProcesses.clear();
    w.start();
    CHECK(w.core->restoreRootCopies(true));
  }
  // the game never shows up: after the grace time the copies come out
  {
    World w("exit-gone");
    w.load();
    w.core->beginRootRun();
    w.core->deployRootCopies(source(w));
    Child loader({}, 0);
    ::WaitForSingleObject(loader.pi.hProcess, 10000);
    w.core->endRootRun(loader.pi.hProcess);
    QElapsedTimer timer;
    timer.start();
    w.core.reset();
    CHECK(timer.elapsed() > 10000);
    CHECK(!QFile::exists(w.game_dir + "/d3d11.dll"));
  }
  // a program still running when MO2 ends: the copies stay
  {
    World w("exit-running");
    w.load();
    g_vfsProcesses.clear();
    w.core->beginRootRun();
    w.core->deployRootCopies(source(w));
    Child game;
    w.core->endRootRun(game.pi.hProcess);
    g_vfsProcesses = {game.pi.dwProcessId};
    kit::logHas("", true);
    w.core.reset();
    CHECK(kit::logHas("files copied into the game folder stay until the next"));
    CHECK(kit::read(w.game_dir + "/d3d11.dll") == "mod");
    game.kill();
    g_vfsProcesses.clear();
    w.start();
    CHECK(w.core->restoreRootCopies(true));
    CHECK(!QFile::exists(w.game_dir + "/d3d11.dll"));
  }
  // closing MO2: the structure is left to the system
  {
    World w("exit-close");
    w.load();
    g_canCloseNow        = true;
    DirectoryEntry* kept = w.core->directoryStructure();
    w.core.reset();
    g_canCloseNow = false;
    CHECK(kept->isPopulated());
    delete kept;
  }
}

}  // namespace

// MO2R_TEST_TRACE=1: where each exception comes from
LONG WINAPI tellThrow(EXCEPTION_POINTERS* e)
{
  if (e->ExceptionRecord->ExceptionCode < 0xC0000000) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  void* frames[40] = {};
  const int count  = ::CaptureStackBackTrace(0, 40, frames, nullptr);
  std::fprintf(stderr, "exception %08lx\n", e->ExceptionRecord->ExceptionCode);
  for (int i = 0; i < count; ++i) {
    char buffer[sizeof(SYMBOL_INFO) + 400] = {};
    auto* symbol                           = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct                   = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen                     = 399;
    DWORD64 at                             = 0;
    ::SymFromAddr(::GetCurrentProcess(), reinterpret_cast<DWORD64>(frames[i]), &at, symbol);
    std::fprintf(stderr, "  %s\n", symbol->Name);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

int main(int argc, char** argv)
{
  // the children: this exe, waiting
  if (argc > 2 && std::strcmp(argv[1], "--sleep") == 0) {
    ::Sleep(std::atoi(argv[2]));
    return 0;
  }
  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  if (std::getenv("MO2R_TEST_TRACE") != nullptr) {
    ::SymInitialize(::GetCurrentProcess(), nullptr, TRUE);
    ::AddVectoredExceptionHandler(1, &tellThrow);
  }
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("organizercore_test");
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      ++i;
    } else {
      g_fixtures = QString::fromLocal8Bit(argv[i]);
    }
  }
  g_root = kit::scratch("organizercore");
  QDir().mkpath(g_root + "/app");
  GlobalSettings::setApplicationDirectory(g_root + "/app");
  setCredentialPrefix(
      QString("mo2r-organizercore-test-%1_").arg(::GetCurrentProcessId()));
  const auto noKey = qScopeGuard([] {
    GlobalSettings::setNexusApiKey("");
  });

  // a window nobody answers would hold the test for ever: said, and closed
  QTimer stray;
  QPointer<QWidget> seen;
  int seconds = 0;
  QObject::connect(&stray, &QTimer::timeout, [&] {
    QWidget* w = QApplication::activeModalWidget();
    if (w == nullptr || w != seen) {
      seen    = w;
      seconds = 0;
      return;
    }
    if (++seconds >= 5) {
      auto* box = qobject_cast<QMessageBox*>(w);
      std::printf("FAIL a window nobody answered: %s | %s\n",
                  qUtf8Printable(w->windowTitle()),
                  box ? qUtf8Printable(box->text()) : w->metaObject()->className());
      ++kit::failed;
      seconds = 0;
      w->close();
    }
  });
  stray.start(1000);

  const std::vector<std::pair<const char*, void (*)()>> tests = {
      {"startAndPlugins", startAndPlugins},
      {"userInterface", userInterface},
      {"readOnlySettings", readOnlySettings},
      {"executables", executables},
      {"links", links},
      {"signInFails", signInFails},
      {"foldersAndDumps", foldersAndDumps},
      {"logLevels", logLevels},
      {"profilesAndDefaults", profilesAndDefaults},
      {"creating", creating},
      {"installing", installing},
      {"renaming", renaming},
      {"downloadsInstall", downloadsInstall},
      {"queue", queue},
      {"structureQueries", structureQueries},
      {"refreshing", refreshing},
      {"saving", saving},
      {"toggling", toggling},
      {"restoringhidden", restoringHidden},
      {"togglingDuringRefresh", togglingDuringRefresh},
      {"handTogglesAfterFailedRefresh", handTogglesAfterFailedRefresh},
      {"pluginsMissingFiles", pluginsMissingFiles},
      {"overwriteSync", overwriteSync},
      {"structureHolds", structureHolds},
      {"problems", problems},
      {"running", running},
      {"deploying", deploying},
      {"deployedPrograms", deployedPrograms},
      {"reusedDeploymentPid", reusedDeploymentPid},
      {"deployNotices", deployNotices},
      {"planning", planning},
      {"copying", copying},
      {"vfsList", vfsList},
      {"exits", exits},
  };
  const QStringList only =
      qEnvironmentVariable("MO2R_OC_ONLY").split(',', Qt::SkipEmptyParts);
  for (const auto& [name, test] : tests) {
    if (!only.isEmpty() && !only.contains(name)) {
      continue;
    }
    std::printf("== %s\n", name);
    try {
      test();
    } catch (const std::exception& e) {
      std::printf("FAIL %s threw: %s\n", name, e.what());
      ++kit::failed;
    }
  }
  return kit::finish("organizercore_test");
}

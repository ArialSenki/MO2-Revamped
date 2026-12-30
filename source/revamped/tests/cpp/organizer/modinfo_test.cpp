// MO2 Revamped: tests for the ModInfo classes (not shipped): modinfo.cpp, modinforegular.cpp,
// modinfowithconflictinfo.cpp and the backup, separator, foreign and Overwrite kinds, on mod
// folders in a temporary instance. The real Settings and categories, and a real directory
// structure for the conflicts; the core, the plugins, the game's features and Nexus are
// stand-ins (modinfo_fakes.h, force-included by coverage.ps1) and the Recycle Bin is
// replaced (ModInfo::setRemoveForTest), so nothing of the test reaches the user's.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modinfo_test
#include "modinfobackup.h"
#include "../fault_seam.h"
#include "modinfoforeign.h"
#include "modinfooverwrite.h"
#include "modinforegular.h"
#include "modinfoseparator.h"

#include "categories.h"
#include "modinfo_testgame.h"
#include "settings.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <ifiletree.h>

#include <QApplication>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

#include <atomic>
#include <thread>

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

namespace
{
QString g_root;
QString g_mods;
Settings* g_settings = nullptr;

// ---- the features

// valid when the mod has a textures folder or an esp
class Checker : public ModDataChecker
{
public:
  CheckReturn dataLooksValid(std::shared_ptr<const IFileTree> tree) const override
  {
    return tree->exists("textures") || tree->exists("plugin.esp") ? CheckReturn::VALID
                                                                  : CheckReturn::INVALID;
  }
};

class Content : public ModDataContent
{
public:
  std::vector<ModDataContent::Content> getAllContents() const override { return {}; }
  std::vector<int> getContentsFor(std::shared_ptr<const IFileTree> tree) const override
  {
    std::vector<int> result;
    if (tree->exists("textures")) {
      result.push_back(3);
    }
    if (tree->exists("plugin.esp")) {
      result.push_back(7);
    }
    return result;
  }
};

class Unmanaged : public UnmanagedMods
{
public:
  QStringList m_mods;
  QMap<QString, QString> m_files;
  mutable std::vector<bool> m_asked;

  QStringList mods(bool onlyOfficial) const override
  {
    m_asked.push_back(onlyOfficial);
    return m_mods;
  }
  QString displayName(const QString& name) const override { return name + " shown"; }
  QFileInfo referenceFile(const QString& name) const override
  {
    return QFileInfo(m_files.value(name));
  }
  QStringList secondaryFiles(const QString& name) const override
  {
    return {m_files.value(name) + ".bsa"};
  }
};

Game g_game;
OrganizerCore g_core;
std::shared_ptr<Checker> g_checker = std::make_shared<Checker>();
std::shared_ptr<Content> g_content = std::make_shared<Content>();
std::shared_ptr<Plugins> g_plugins = std::make_shared<Plugins>();

// ---- the Recycle Bin

QStringList g_removed;
bool g_removeWorks   = true;
bool g_removeAborted = false;

ShellRemoveResult fakeRemove(const QStringList& paths, bool recycle, QWidget*)
{
  ShellRemoveResult result;
  for (const QString& path : paths) {
    g_removed.append((recycle ? "recycle " : "delete ") + path);
    if (g_removeWorks) {
      QDir(path).removeRecursively();
    } else {
      result.remaining.append(path);
    }
  }
  result.aborted = g_removeAborted;
  return result;
}

// ---- Windows' own windows (a rename of a folder in use), closed by a thread

class NativeWatcher
{
public:
  NativeWatcher() : m_thread([this] { run(); }) {}
  ~NativeWatcher()
  {
    m_stop = true;
    m_thread.join();
  }

private:
  static BOOL CALLBACK enumProc(HWND h, LPARAM)
  {
    wchar_t cls[32] = {};
    ::GetClassNameW(h, cls, 32);
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    if (pid == ::GetCurrentProcessId() && ::IsWindowVisible(h) &&
        (std::wcscmp(cls, L"#32770") == 0 ||
         std::wcscmp(cls, L"OperationStatusWindow") == 0)) {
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
      ::EnumWindows(enumProc, 0);
      ::Sleep(15);
    }
  }
  std::atomic<bool> m_stop{false};
  std::thread m_thread;
};

// a file nobody else can open or move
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

// ---- helpers

QString modDir(const QString& name)
{
  return g_mods + "/" + name;
}

// a mod folder with a meta.ini of these values
QString makeFolder(const QString& name, const QVariantMap& meta = {})
{
  const QString dir = modDir(name);
  QDir().mkpath(dir);
  if (!meta.isEmpty()) {
    QSettings ini(dir + "/meta.ini", QSettings::IniFormat);
    for (auto it = meta.begin(); it != meta.end(); ++it) {
      ini.setValue(it.key(), it.value());
    }
  }
  return dir;
}

QSharedPointer<ModInfoRegular> regular(const ModInfo::Ptr& mod)
{
  return mod.dynamicCast<ModInfoRegular>();
}

// a fresh registry with one regular mod of this folder
ModInfo::Ptr only(const QString& name, const QVariantMap& meta = {})
{
  ModInfo::clear();
  makeFolder(name, meta);
  ModInfo::Ptr mod = g_core.makeMod(modDir(name));
  OrganizerCore::reindex();
  return mod;
}

QVariant metaValue(const QString& name, const QString& key)
{
  QSettings ini(modDir(name) + "/meta.ini", QSettings::IniFormat);
  return ini.value(key);
}

std::vector<ModInfo::EFlag> sorted(std::vector<ModInfo::EFlag> flags)
{
  std::sort(flags.begin(), flags.end());
  return flags;
}

bool has(const ModInfo::Ptr& mod, ModInfo::EFlag flag)
{
  const auto flags = mod->getFlags();
  return std::find(flags.begin(), flags.end(), flag) != flags.end();
}

QString allCalls()
{
  const QString result = mi_fakes::calls.join("|");
  mi_fakes::calls.clear();
  return result;
}

void setFeatures(std::vector<std::shared_ptr<GameFeature>> features)
{
  g_core.container.m_features.features = std::move(features);
}

QDateTime daysAgo(int days)
{
  return QDateTime::currentDateTimeUtc().addDays(-days);
}

// ---------------------------------------------------------------------------------
// the names
// ---------------------------------------------------------------------------------
void names()
{
  CHECK(ModInfo::isSeparatorName("Textures_separator"));
  CHECK(!ModInfo::isSeparatorName("Textures"));
  CHECK(ModInfo::isBackupName("Textures_backup"));
  CHECK(ModInfo::isBackupName("Textures_backup2"));
  CHECK(!ModInfo::isBackupName("Textures"));
  CHECK(ModInfo::isReservedDeviceName("nul.txt"));
  CHECK(!ModInfo::isReservedDeviceName("null"));

  // without a game yet, only the names MO2 makes itself
  qApp->setProperty("managed_game", QVariant());
  CHECK(ModInfo::isReservedModName("Data"));
  CHECK(ModInfo::isReservedModName("overwrite"));
  CHECK(!ModInfo::isReservedModName("Extra"));

  g_game.m_secondary = {{"Extra", QDir(g_root + "/extra")}};
  qApp->setProperty("managed_game",
                    QVariant::fromValue(static_cast<IPluginGame*>(&g_game)));
  CHECK(ModInfo::isReservedModName("extra"));
  CHECK(!ModInfo::isReservedModName("Textures"));
  CHECK(ModInfo::reservedModNameMessage("  data ").contains("\"data\""));
  g_game.m_secondary.clear();
}

// ---------------------------------------------------------------------------------
// reading meta.ini
// ---------------------------------------------------------------------------------
void readingMeta()
{
  const QDateTime query = daysAgo(3);
  QVariantMap meta{
      {"comments", "a comment"},
      {"notes", "a note"},
      {"gameName", "Skyrim"},
      {"modid", 123},
      {"version", "1.2"},
      {"newestVersion", "1.3"},
      {"ignoredVersion", "1.1"},
      {"installationFile", "file.7z"},
      {"nexusDescription", "described"},
      {"nexusFileStatus", 2},
      {"nexusCategory", 54},
      {"repository", "Nexus"},
      {"converted", true},
      {"url", "https://example.com/x"},
      {"hasCustomURL", true},
      {"lastNexusQuery", query.toString(Qt::ISODate)},
      {"lastNexusUpdate", daysAgo(2).toString(Qt::ISODate)},
      {"nexusLastModified", daysAgo(5).toString(Qt::ISODate)},
      {"color", QColor(Qt::red)},
      {"tracked", true},
      {"endorsed", 1},
      // a good category, one that doesn't exist, a negative one, text and "None"
      {"category", "20,10,-1,abc,999,0"},
  };
  makeFolder("Read", meta);
  {
    QSettings ini(modDir("Read") + "/meta.ini", QSettings::IniFormat);
    ini.beginWriteArray("installedFiles");
    ini.setArrayIndex(0);
    ini.setValue("modid", 123);
    ini.setValue("fileid", 4);
    ini.endArray();
    ini.beginWriteArray("INI Tweaks");
    ini.setArrayIndex(0);
    ini.setValue("name", "quality.ini");
    ini.endArray();
    ini.setValue("Plugins/tool/answer", 42);
    ini.setValue("Plugins/tool/word", "yes");
  }
  g_settings->nexus().setEndorsementIntegration(true);
  g_settings->nexus().setTrackedIntegration(true);
  setFeatures({});

  ModInfo::Ptr mod = only("Read");
  CHECK(mod->name() == "Read");
  CHECK(mod->internalName() == "Read");
  CHECK(mod->absolutePath() == modDir("Read"));
  CHECK(mod->isRegular() && !mod->isBackup() && !mod->isSeparator() &&
        !mod->isForeign() && !mod->isOverwrite());
  CHECK(mod->comments() == "a comment");
  CHECK(mod->notes() == "a note");
  CHECK(mod->gameName() == "Skyrim");
  CHECK(mod->nexusId() == 123);
  CHECK(mod->version() == VersionInfo("1.2"));
  CHECK(mod->newestVersion() == VersionInfo("1.3"));
  CHECK(mod->ignoredVersion() == VersionInfo("1.1"));
  CHECK(mod->installationFile() == "file.7z");
  CHECK(mod->getNexusDescription() == "described");
  CHECK(mod->getNexusFileStatus() == 2);
  CHECK(mod->getNexusCategory() == 54);
  CHECK(mod->repository() == "Nexus");
  CHECK(mod->converted());
  CHECK(!mod->validated());
  CHECK(mod->url() == "https://example.com/x");
  CHECK(mod->hasCustomURL());
  CHECK(mod->getLastNexusQuery().toSecsSinceEpoch() == query.toSecsSinceEpoch());
  CHECK(mod->getLastNexusUpdate().isValid());
  CHECK(mod->getNexusLastModified().isValid());
  CHECK(mod->color() == QColor(Qt::red));
  CHECK(mod->trackedState() == TrackedState::TRACKED_TRUE);
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_TRUE);
  CHECK(mod->primaryCategory() == 20);
  CHECK((mod->getCategories() == std::set<int>{10, 20}));
  CHECK((mod->installedFiles() == std::set<std::pair<int, int>>{{123, 4}}));
  CHECK(mod->getIniTweaks().size() == 1);
  CHECK(mod->getIniTweaks().at(0) == modDir("Read") + "/INI Tweaks/quality.ini");
  CHECK(mod->pluginSetting("tool", "answer", 0).toInt() == 42);
  CHECK(mod->pluginSetting("tool", "missing", 5).toInt() == 5);
  CHECK(mod->pluginSetting("other", "answer", 6).toInt() == 6);
  CHECK(mod->pluginSettings("tool").size() == 2);
  CHECK(mod->pluginSettings("other").empty());
  CHECK(mod->creationTime() == QFileInfo(modDir("Read")).birthTime());
  auto read = regular(mod);
  CHECK(read->isConverted() && !read->isValidated() && !read->isAlternate());
  CHECK(mod->canBeEnabled() && !mod->alwaysEnabled() && !mod->alwaysDisabled());
  // converted, valid (no checker), tracked, notes
  CHECK((sorted(mod->getFlags()) ==
         sorted({ModInfo::FLAG_TRACKED, ModInfo::FLAG_NOTES})));
  g_settings->nexus().setTrackedIntegration(false);
  CHECK(!has(mod, ModInfo::FLAG_TRACKED));
  CHECK(mod->hasFlag(ModInfo::FLAG_NOTES));
  CHECK(!mod->hasFlag(ModInfo::FLAG_TRACKED));
  CHECK(!mod->hasFlag(ModInfo::FLAG_BACKUP));
  CHECK(!mod->hasFlag(ModInfo::FLAG_SEPARATOR));
  CHECK(!mod->hasFlag(ModInfo::FLAG_OVERWRITE));
  CHECK(!mod->hasFlag(ModInfo::FLAG_FOREIGN));
  CHECK(mod->hasAnyOfTheseFlags({ModInfo::FLAG_TRACKED, ModInfo::FLAG_NOTES}));
  CHECK(!mod->hasAnyOfTheseFlags({ModInfo::FLAG_TRACKED, ModInfo::FLAG_BACKUP}));

  // A stale primary is replaced by the first surviving ID, without
  // rewriting the file on read or picking the smallest surviving ID.
  auto stale = only("DeletedPrimary", {{"category", "999,20,10"}});
  CHECK(stale->primaryCategory() == 20);
  CHECK((stale->getCategories() == std::set<int>{10, 20}));
  CHECK(metaValue("DeletedPrimary", "category").toString() == "999,20,10");
  CHECK(only("NegativePrimary", {{"category", "-1,10"}})->primaryCategory() == 10);
  CHECK(only("NoValidPrimary", {{"category", "-1,999,0"}})->primaryCategory() == -1);

  // the other endorsement values
  for (const auto& [value, state] :
       std::vector<std::pair<QVariant, EndorsedState>>{
           {0, EndorsedState::ENDORSED_FALSE},
           {3, EndorsedState::ENDORSED_NEVER},
           {2, EndorsedState::ENDORSED_UNKNOWN},
           {9, EndorsedState::ENDORSED_UNKNOWN},
           // what an old MO wrote: a boolean
           {"true", EndorsedState::ENDORSED_TRUE},
           {"false", EndorsedState::ENDORSED_FALSE},
           {QStringList{"a", "b"}, EndorsedState::ENDORSED_FALSE}}) {
    ModInfo::Ptr m = only("Endorsed", {{"modid", 5}, {"endorsed", value}});
    CHECK(m->endorsedState() == state);
    CHECK(has(m, ModInfo::FLAG_NOTENDORSED) ==
          (state == EndorsedState::ENDORSED_FALSE));
  }
  g_settings->nexus().setEndorsementIntegration(false);
  CHECK(!has(only("Endorsed", {{"modid", 5}, {"endorsed", 0}}),
             ModInfo::FLAG_NOTENDORSED));
  g_settings->nexus().setEndorsementIntegration(true);

  // the game: the managed one under any of its names, or another one
  CHECK(!regular(only("G1", {{"gameName", "skyrimse"}}))->isAlternate());
  CHECK(!regular(only("G2", {{"gameName", "Skyrim Special Edition"}}))->isAlternate());
  CHECK(!regular(only("G3", {{"gameName", "SkyrimSpecialEdition"}}))->isAlternate());
  CHECK(!regular(only("G4", {{"gameName", ""}}))->isAlternate());
  ModInfo::Ptr alternate = only("G5", {{"gameName", "Oblivion"}});
  CHECK(regular(alternate)->isAlternate());
  CHECK(has(alternate, ModInfo::FLAG_ALTERNATE_GAME));
  alternate->markConverted(true);
  CHECK(!has(alternate, ModInfo::FLAG_ALTERNATE_GAME));
  CHECK(metaValue("G5", "converted").toBool());

  // a script extender's mod counts as valid
  QVariantMap extender{{"scriptExtender/name", "skse"}};
  CHECK(only("Extender", extender)->validated());

  // no meta.ini at all: the defaults
  ModInfo::Ptr bare = only("Bare");
  CHECK(bare->gameName() == "SkyrimSE");
  CHECK(bare->nexusId() == -1);
  CHECK(bare->repository() == "Nexus");
  CHECK(bare->getNexusFileStatus() == 1);
  CHECK(bare->trackedState() == TrackedState::TRACKED_FALSE);
  CHECK(bare->endorsedState() == EndorsedState::ENDORSED_UNKNOWN);
  CHECK(bare->primaryCategory() == -1);
  CHECK(!bare->hasCustomURL());
  CHECK(bare->getIniTweaks().empty());

  // the custom URL, with and without the flag
  CHECK(only("U1", {{"modid", 0}, {"url", "http://a.com"}})->hasCustomURL());
  CHECK(!only("U2", {{"modid", 7}, {"url", "http://a.com"}})->hasCustomURL());
  CHECK(!only("U3", {{"modid", 0}})->hasCustomURL());
  CHECK(!only("U4", {{"hasCustomURL", true}})->hasCustomURL());
  CHECK(!only("U5", {{"hasCustomURL", false}, {"url", "http://a.com"}})->hasCustomURL());
}

// the month of a current Nexus file name, once read as the mod's id
void monthAsId()
{
  const QString file = "Nice Mod 1234 1.5 2026-07-14T10-00Z abc.7z";
  QVariantMap meta{{"modid", 7},
                   {"installationFile", file},
                   {"version", "d2026.7.14"},
                   {"newestVersion", "9"},
                   {"ignoredVersion", "9"},
                   {"nexusDescription", "of another mod"},
                   {"nexusFileStatus", 4},
                   {"nexusCategory", 3},
                   {"tracked", true},
                   {"endorsed", 1},
                   {"lastNexusQuery", daysAgo(1).toString(Qt::ISODate)},
                   {"lastNexusUpdate", daysAgo(1).toString(Qt::ISODate)}};
  makeFolder("Month", meta);
  {
    QSettings ini(modDir("Month") + "/meta.ini", QSettings::IniFormat);
    ini.beginWriteArray("installedFiles");
    ini.setArrayIndex(0);
    ini.setValue("modid", 7);
    ini.setValue("fileid", 1);
    ini.setArrayIndex(1);
    ini.setValue("modid", 99);
    ini.setValue("fileid", 2);
    ini.endArray();
  }
  kit::logLines().clear();
  {
    ModInfo::Ptr mod = only("Month");
    CHECK(mod->nexusId() == 1234);
    CHECK(mod->version() == VersionInfo("1.5"));
    CHECK(!mod->newestVersion().isValid());
    CHECK(!mod->ignoredVersion().isValid());
    CHECK(mod->getNexusDescription().isEmpty());
    CHECK(mod->getNexusFileStatus() == 1);
    CHECK(mod->getNexusCategory() == 0);
    CHECK(!mod->getLastNexusQuery().isValid());
    CHECK(!mod->getLastNexusUpdate().isValid());
    CHECK(mod->trackedState() == TrackedState::TRACKED_FALSE);
    CHECK(mod->endorsedState() == EndorsedState::ENDORSED_UNKNOWN);
    CHECK((mod->installedFiles() == std::set<std::pair<int, int>>{{99, 2}}));
    CHECK(kit::logHas("was the month in its file name"));
  }
  ModInfo::clear();  // saved by the destructor
  CHECK(metaValue("Month", "modid").toInt() == 1234);

  // a version the user typed stays; an id that isn't the month stays
  meta["version"] = "2.0";
  CHECK(only("Month2", meta)->version() == VersionInfo("2.0"));
  meta["modid"] = 8;
  CHECK(only("Month3", meta)->nexusId() == 8);
}

// ---------------------------------------------------------------------------------
// changing and saving
// ---------------------------------------------------------------------------------
void saving()
{
  ModInfo::Ptr mod = only("Save", {{"modid", 5}, {"endorsed", 1}, {"tracked", true}});
  mod->setComments("c");
  mod->setNotes("n");
  mod->setNexusCategory(42);
  mod->setGameName("skyrimse");
  CHECK(mod->getNexusCategory() == 42);
  mod->setGameName("Oblivion");
  CHECK(mod->getNexusCategory() == 0);
  mod->setVersion(VersionInfo("2.1"));
  mod->setNewestVersion(VersionInfo("2.2"));
  mod->setNewestVersion(VersionInfo("2.2"));  // the same: nothing new
  mod->setNexusDescription("text");
  mod->setNexusDescription("text");
  mod->setInstallationFile("a.zip");
  mod->addInstalledFile(5, 6);
  mod->setColor(QColor(Qt::blue));
  mod->setCategory(30, true);
  mod->setCategory(10, true);
  mod->setUrl("https://b.com");
  mod->setRepository("Elsewhere");
  mod->saveMeta();
  CHECK(metaValue("Save", "comments").toString() == "c");
  CHECK(metaValue("Save", "notes").toString() == "n");
  CHECK(metaValue("Save", "gameName").toString() == "Oblivion");
  CHECK(metaValue("Save", "version").toString() == VersionInfo("2.1").canonicalString());
  CHECK(metaValue("Save", "newestVersion").toString() ==
        VersionInfo("2.2").canonicalString());
  CHECK(metaValue("Save", "nexusDescription").toString() == "text");
  CHECK(metaValue("Save", "installationFile").toString() == "a.zip");
  CHECK(metaValue("Save", "repository").toString() == "Elsewhere");
  CHECK(metaValue("Save", "url").toString() == "https://b.com");
  CHECK(metaValue("Save", "hasCustomURL").toBool());
  CHECK(metaValue("Save", "category").toString() == "30,10");
  CHECK(metaValue("Save", "color").value<QColor>() == QColor(Qt::blue));
  CHECK(metaValue("Save", "installedFiles/size").toInt() == 1);
  CHECK(metaValue("Save", "endorsed").toInt() == 1);
  CHECK(metaValue("Save", "tracked").toInt() == 1);

  // the repository alone is saved too
  mod->setRepository("Nexus");
  mod->saveMeta();
  CHECK(metaValue("Save", "repository").toString() == "Nexus");
  mod->setRepository("Nexus");  // the same

  // endorsement and tracking
  mod->setIsEndorsed(false);
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_FALSE);
  mod->setNeverEndorse();
  mod->setIsEndorsed(true);  // never means never
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_NEVER);
  mod->setIsTracked(true);  // the same
  mod->setIsTracked(false);
  CHECK(mod->trackedState() == TrackedState::TRACKED_FALSE);

  // a new Nexus id forgets what Nexus said about the old one
  mod->setNexusCategory(42);
  mod->setNexusID(5);
  CHECK(mod->getNexusCategory() == 42);
  CHECK(mod->getNexusDescription() == "text");
  mod->addInstalledFile(77, 1);
  mod->setNexusID(50);
  CHECK(mod->getNexusCategory() == 0);
  CHECK(mod->nexusId() == 50);
  CHECK(mod->getNexusDescription().isEmpty());
  CHECK(!mod->newestVersion().isValid());
  CHECK((mod->installedFiles() == std::set<std::pair<int, int>>{{77, 1}}));

  // the setters that save at once
  QSignalSpy updated(mod.data(), &ModInfo::modDetailsUpdated);
  mod->setNexusFileStatus(6);
  CHECK(metaValue("Save", "nexusFileStatus").toInt() == 6);
  const QDateTime when = daysAgo(4);
  mod->setLastNexusUpdate(when);
  mod->setLastNexusQuery(when);
  mod->setNexusLastModified(when);
  mod->setNexusCategory(8);
  CHECK(metaValue("Save", "lastNexusUpdate").toString() == when.toString(Qt::ISODate));
  CHECK(metaValue("Save", "lastNexusQuery").toString() == when.toString(Qt::ISODate));
  CHECK(metaValue("Save", "nexusLastModified").toString() == when.toString(Qt::ISODate));
  CHECK(metaValue("Save", "nexusCategory").toInt() == 8);
  mod->markValidated(true);
  CHECK(metaValue("Save", "validated").toBool());
  CHECK(updated.count() == 5);

  // plugin settings are saved at once, and so is clearing them
  CHECK(mod->setPluginSetting("tool", "key", "value"));
  CHECK(metaValue("Save", "Plugins/tool/key").toString() == "value");
  CHECK(mod->clearPluginSettings("nobody").empty());
  const auto cleared = mod->clearPluginSettings("tool");
  CHECK(cleared.size() == 1 && cleared.at("key").toString() == "value");
  CHECK(!metaValue("Save", "Plugins/tool/key").isValid());

  // nothing changed: nothing written
  QFile::remove(modDir("Save") + "/meta.ini");
  mod->saveMeta();
  CHECK(!QFile::exists(modDir("Save") + "/meta.ini"));

  // the folder is gone: nothing written
  mod->setComments("later");
  QDir(modDir("Save")).removeRecursively();
  mod->saveMeta();
  CHECK(!QFileInfo::exists(modDir("Save")));
  ModInfo::clear();
  mod.reset();

  // a meta.ini that can't be read
  {
    ModInfo::Ptr broken = only("Broken");
    kit::write(modDir("Broken") + "/meta.ini", "[General\nnonsense");
    broken->setComments("x");
    kit::logLines().clear();
    broken->saveMeta();
    CHECK(kit::logHas("failed to write"));
    CHECK(kit::read(modDir("Broken") + "/meta.ini") == "[General\nnonsense");
    QFile::remove(modDir("Broken") + "/meta.ini");
    ModInfo::clear();
  }
  // and one that can't be written
  {
    ModInfo::Ptr locked = only("Locked", {{"comments", "old"}});
    locked->setComments("new");
    QFile ini(modDir("Locked") + "/meta.ini");
    CHECK(ini.setPermissions(QFileDevice::ReadOwner));
    kit::logLines().clear();
    locked->saveMeta();
    CHECK(kit::logHas("failed to write"));
    CHECK(ini.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    locked->saveMeta();
    CHECK(metaValue("Locked", "comments").toString() == "new");
    ModInfo::clear();
  }
}

// ---------------------------------------------------------------------------------
// updates, categories, descriptions
// ---------------------------------------------------------------------------------
void updates()
{
  ModInfo::Ptr mod = only("Update", {{"version", "1.0"}});
  CHECK(!mod->updateAvailable());
  CHECK(!mod->downgradeAvailable());
  CHECK(!mod->updateIgnored());
  mod->setNewestVersion(VersionInfo("1.1"));
  CHECK(mod->updateAvailable());
  CHECK(!mod->downgradeAvailable());
  mod->ignoreUpdate(true);
  CHECK(mod->updateIgnored());
  CHECK(!mod->updateAvailable());
  CHECK(!mod->downgradeAvailable());
  mod->ignoreUpdate(false);
  CHECK(!mod->updateIgnored());
  mod->setNewestVersion(VersionInfo("0.9"));
  CHECK(!mod->updateAvailable());
  CHECK(mod->downgradeAvailable());
  mod->setNewestVersion(VersionInfo("0.0"));
  CHECK(!mod->newestVersion().isValid());
  CHECK(!mod->downgradeAvailable() && !mod->updateAvailable());
  mod->setNewestVersion(VersionInfo("0.9"));
  CHECK(mod->downgradeAvailable());
  Settings::instance().setInstanceValue("Settings/ignoreOlderNexus", true);
  CHECK(!mod->downgradeAvailable() && !mod->updateIgnored());
  mod->setNewestVersion(VersionInfo("1.2"));
  CHECK(mod->updateAvailable());
  mod->setNewestVersion(VersionInfo("0.9"));
  Settings::instance().setInstanceValue("Settings/ignoreOlderNexus", false);
  CHECK(mod->downgradeAvailable());
  // an old or removed file always has an update
  mod->setNexusFileStatus(4);
  CHECK(mod->updateAvailable());
  mod->setNexusFileStatus(6);
  CHECK(mod->updateAvailable());
  // and so does one its author archived (upstream ca7a149)
  mod->setNexusFileStatus(7);
  CHECK(mod->updateAvailable());
  // a current one doesn't
  mod->setNexusFileStatus(1);
  CHECK(!mod->updateAvailable());

  // when it can be checked again
  CHECK(!mod->canBeUpdated());  // no Nexus id
  mod->setNexusID(12);
  CHECK(mod->canBeUpdated());
  mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  CHECK(!mod->canBeUpdated());
  CHECK(mod->getExpires() > QDateTime::currentDateTimeUtc());
}

void categories()
{
  CategoryFactory& factory = CategoryFactory::instance();
  ModInfo::Ptr mod         = only("Categories");
  CHECK(mod->getDescription().isEmpty());
  mod->setCategory(20, true);
  CHECK(mod->primaryCategory() == 20);
  mod->setCategory(30, true);
  CHECK(mod->primaryCategory() == 20);
  CHECK((mod->categories() == QStringList{"Clothing", "Weapons"}));
  const QString description = mod->getDescription();
  CHECK(description.startsWith("Categories: <br>"));
  CHECK(description.contains("<i>Clothing</i></span> , <span"));
  // Clothing is under Armor
  CHECK(mod->categorySet(10));
  CHECK(!mod->removeCategory("Armor"));  // inherited, never assigned directly
  CHECK(mod->categorySet(20));
  CHECK(!mod->categorySet(31));
  mod->setCategory(20, false);
  CHECK(mod->primaryCategory() == 30);
  mod->setCategory(25, false);  // not there
  mod->setCategory(30, false);
  CHECK(mod->primaryCategory() == -1);
  mod->setPrimaryCategory(10);
  CHECK(mod->primaryCategory() == 10);
  CHECK(mod->getCategories() == std::set<int>{10});
  mod->setPrimaryCategory(999);
  mod->setCategory(0, true);
  CHECK(mod->primaryCategory() == 10 && mod->getCategories() == std::set<int>{10});

  // by name
  mod->addCategory("Weapons");
  CHECK(mod->categorySet(30));
  mod->addCategory("Brand new");
  CHECK(factory.getCategoryID("Brand new") > 0);
  CHECK(mod->categories().contains("Brand new"));
  CHECK(mod->removeCategory("Brand new"));
  CHECK(!mod->removeCategory("Brand new"));  // not set any more
  CHECK(!mod->removeCategory("No such category"));

  // from Nexus's ids: the one mapped to it, saved with the mod
  ModInfo::Ptr fromNexus = only("FromNexus");
  fromNexus->addNexusCategory(100);  // mapped to Armor (10)
  CHECK((fromNexus->getCategories() == std::set<int>{10}));
  CHECK(fromNexus->primaryCategory() == 10);
  CHECK((fromNexus->categories() == QStringList{"Armor"}));
  fromNexus->addNexusCategory(555);  // not mapped: nothing, not "None"
  CHECK((fromNexus->getCategories() == std::set<int>{10}));
  fromNexus->saveMeta();
  CHECK(metaValue("FromNexus", "category").toString() == "10,");
}

void pluginCategories()
{
  auto& factory       = CategoryFactory::instance();
  const auto original = qApp->property("dataPath").toString();
  const auto path     = g_root + "/pluginCategories";
  const auto file     = path + "/categories.dat";
  kit::write(file, "10|AB|0\n20|A B|0\n30|Other|0\n40|Duplicate|10\n50|Duplicate|20\n");
  kit::write(path + "/nexuscatmap.dat", "");
  qApp->setProperty("dataPath", path);
  factory.loadCategories();
  const auto count = factory.numCategories();
  const auto bytes = kit::read(file);
  auto mod         = only("PluginCategories", {{"category", "10,20,40"}});
  const auto ids   = mod->getCategories();
  QSignalSpy changed(&factory, &CategoryFactory::modCategoriesChanged);
  QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);

  // Neither create a duplicate nor silently address AB or A B by another name.
  const QStringList invalid{"A|B", "A|B", "|", "A\rB", "A\nB", "", "  \t ",
                            QStringLiteral("A\0B"), QString(1, QChar(0xd800)),
                            "Duplicate"};
  for (const auto& name : invalid) {
    mod->addCategory(name);
    CHECK(!mod->removeCategory(name));
  }
  CHECK(factory.numCategories() == count && kit::read(file) == bytes);
  CHECK(mod->getCategories() == ids && mod->primaryCategory() == 10);
  CHECK(changed.isEmpty() && saved.isEmpty());

  // Existing categories do not save the catalog. Notify the mod list once
  // for each real change, even when the plugin repeats its request.
  mod->addCategory("Other");
  mod->addCategory("Other");
  CHECK(mod->categorySet(30) && changed.count() == 1);
  CHECK(!changed.isEmpty() && changed.first().first().toString() == mod->internalName());
  CHECK(mod->removeCategory("Other"));
  CHECK(!mod->removeCategory("Other"));
  CHECK(mod->getCategories() == ids && changed.count() == 2 && saved.isEmpty());

  // The catalog became unwritable after it was loaded. Only a successful
  // retry may assign the new ID or announce it to the filters.
  {
    Hold locked(file);
    CHECK(locked.ok());
    kit::DialogCloser closer;
    mod->addCategory("Retry");
    CHECK(closer.closed == 1);
  }
  CHECK(factory.getCategoryID("Retry") == -1 && kit::read(file) == bytes);
  CHECK(mod->getCategories() == ids && changed.count() == 2 && saved.isEmpty());
  mod->addCategory("Retry");
  mod->addCategory("Retry");
  CHECK(factory.numCategories() == count + 1 && mod->categories().contains("Retry"));
  CHECK(changed.count() == 3 && saved.count() == 1);
  CHECK(mod->removeCategory("Retry") && changed.count() == 4);
  mod->saveMeta();
  CHECK(metaValue("PluginCategories", "category").toString() == "10,20,40");

  // An old plugin reference must not update a replacement with the same name.
  const auto current = only("PluginCategories");
  mod->addCategory("Other");
  CHECK(mod->removeCategory("Other"));
  CHECK(current->getCategories() == ids && changed.count() == 4);
  qApp->setProperty("dataPath", original);
  factory.loadCategories();
}

void categoryPersistence()
{
  // An unquoted INI list is returned by QSettings as a QStringList.
  const auto dir = makeFolder("Unquoted");
  kit::write(dir + "/meta.ini", "[General]\ncategory=999,30,10,30\nmodid=64532\n");
  auto mod = only("Unquoted");
  CHECK(mod->primaryCategory() == 30);
  CHECK((mod->getCategories() == std::set<int>{10, 30}));
  mod->setPrimaryCategory(10);
  mod->saveMeta();
  CHECK(metaValue("Unquoted", "category").toString() == "10,30");
  makeFolder("Unquoted", {{"category", "20,"}, {"modid", 80455}});
  mod->readMeta();
  CHECK(mod->primaryCategory() == 20 && mod->getCategories() == std::set<int>{20});
  CHECK(ModInfo::getByModID("SkyrimSE", 64532).empty());
  CHECK(ModInfo::getByModID("SkyrimSE", 80455).size() == 1);
  makeFolder("Unquoted", {{"category", "0"}});
  mod->readMeta();
  CHECK(mod->primaryCategory() == -1 && mod->getCategories().empty());
  mod->setNotes("new");
  mod->setNexusCategory(42);
  CHECK(metaValue("Unquoted", "category").toString() == "0");
  mod->setCategory(30, true);
  mod->setCategory(30, false);
  mod->saveMeta();
  CHECK(metaValue("Unquoted", "category").toString() == "-1,");

  // A locked catalog can only offer fallback IDs. Saving another field
  // must preserve custom assignments until the catalog is available again.
  CategoryFactory& factory = CategoryFactory::instance();
  const auto original = qApp->property("dataPath").toString();
  const auto temporary = g_root + "/categoryRecovery";
  kit::write(temporary + "/categories.dat",
             "910|Equipment & Gear|0\n920|<Light>|910\n930|Heavy|910\n"
             "940|Duplicate|920\n950|Duplicate|930\n");
  kit::write(temporary + "/nexuscatmap.dat", "");
  qApp->setProperty("dataPath", temporary);
  {
    Hold locked(temporary + "/categories.dat");
    CHECK(locked.ok());
    factory.loadCategories();
    CHECK(!factory.categoriesReadable());
    mod = only("LockedCatalog", {{"category", "920,910"}, {"nexusCategory", 42}});
    mod->setNotes("keep");
    mod->saveMeta();
    CHECK(metaValue("LockedCatalog", "notes").toString() == "keep");
    CHECK(metaValue("LockedCatalog", "category").toString() == "920,910");
    CHECK(metaValue("LockedCatalog", "nexusCategory").toInt() == 42);
  }
  factory.loadCategories();
  CHECK(factory.categoriesReadable());
  mod->setCategory(930, true);
  CHECK(mod->primaryCategory() == 920);
  CHECK((mod->getCategories() == std::set<int>{910, 920, 930}));
  mod->saveMeta();
  CHECK(metaValue("LockedCatalog", "category").toString() == "920,910,930");
  CHECK(mod->getDescription().contains("Equipment &amp; Gear"));
  CHECK(mod->getDescription().contains("&lt;Light&gt;"));
  const auto count = factory.numCategories();
  mod->addCategory("Duplicate");
  CHECK(factory.numCategories() == count);
  CHECK((mod->getCategories() == std::set<int>{910, 920, 930}));
  mod->setCategory(940, true);
  mod->setCategory(950, true);
  CHECK(!mod->removeCategory("Duplicate"));
  CHECK((mod->getCategories() == std::set<int>{910, 920, 930, 940, 950}));
  CHECK(mod->primaryCategory() == 920);
  mod->saveMeta();
  qApp->setProperty("dataPath", original);
  factory.loadCategories();
  // A filter or tooltip can observe this mod before its list is rebuilt.
  CHECK(mod->categories().isEmpty());
  CHECK(mod->getDescription().isEmpty());
}

void applyUnsetNexusCategory()
{
  const QVariantMap source{{"modid", 64532}, {"nexusCategory", 100}};
  auto mod = regular(only("Unassigned", source));
  CHECK(mod->getCategories().empty());
  mod->setNotes("pending");
  {
    // Applying a cached mapping needs neither a fresh read nor an immediate
    // write. Save the pending note and the category together afterwards.
    Hold locked(modDir("Unassigned") + "/meta.ini");
    CHECK(locked.ok());
    CHECK(mod->applyNexusCategoryIfUnset());
  }
  CHECK(mod->primaryCategory() == 10 && mod->getCategories() == std::set<int>{10});
  CHECK(!mod->applyNexusCategoryIfUnset());
  mod->saveMeta();
  CHECK(metaValue("Unassigned", "category").toString() == "10,");
  CHECK(metaValue("Unassigned", "notes").toString() == "pending");
  mod->readMeta();
  CHECK(mod->primaryCategory() == 10 && !mod->applyNexusCategoryIfUnset());

  auto from = [&](const QString& name, const QVariant& category) {
    auto meta = source;
    meta["category"] = category;
    return regular(only(name, meta));
  };
  CHECK(from("EmptyCategory", "")->applyNexusCategoryIfUnset());
  CHECK(from("ZeroCategory", 0)->applyNexusCategoryIfUnset());
  mod = from("ClearedInMemory", "0");
  mod->setCategory(30, true);
  CHECK(!mod->applyNexusCategoryIfUnset() && mod->primaryCategory() == 30);
  mod->setCategory(30, false);
  CHECK(!mod->applyNexusCategoryIfUnset() && mod->getCategories().empty());
  mod->saveMeta();
  CHECK(!mod->applyNexusCategoryIfUnset());
  CHECK(metaValue("ClearedInMemory", "category").toString() == "-1,");
  mod->readMeta();
  CHECK(!mod->applyNexusCategoryIfUnset());

  int n = 0;
  for (const auto& saved : QStringList{"-1", "-1,", "0,", "999", "0,999", "invalid",
                                       "30,20"}) {
    const auto name = QString("KeepCategory%1").arg(++n);
    mod = from(name, saved);
    const auto before = mod->getCategories();
    CHECK(!mod->applyNexusCategoryIfUnset() && mod->getCategories() == before);
    mod->setComments("keep");
    mod->saveMeta();
    CHECK(metaValue(name, "category").toString() == saved);
  }
  kit::write(makeFolder("ListCategory") + "/meta.ini",
             "[General]\ncategory=0,0\nmodid=64532\nnexusCategory=100\n");
  CHECK(!regular(only("ListCategory"))->applyNexusCategoryIfUnset());
  CHECK(!regular(only("Skip_backup", source))->applyNexusCategoryIfUnset());
  CHECK(!regular(only("Skip_separator", source))->applyNexusCategoryIfUnset());

  mod = from("PendingNexus", "0");
  mod->setRepository("Other");
  CHECK(!mod->applyNexusCategoryIfUnset());
  mod->setRepository(" nEXus ");
  mod->setNexusID(0);
  mod->setNexusCategory(100);
  CHECK(!mod->applyNexusCategoryIfUnset());
  mod->setNexusID(80455);
  CHECK(!mod->applyNexusCategoryIfUnset());
  mod->setNexusCategory(555);  // unmapped
  CHECK(!mod->applyNexusCategoryIfUnset());
  mod->setNexusCategory(100);
  CHECK(metaValue("PendingNexus", "category").toString() == "0");

  auto& factory = CategoryFactory::instance();
  {
    Hold locked(qApp->property("dataPath").toString() + "/categories.dat");
    CHECK(locked.ok());
    factory.loadCategories();
    CHECK(!factory.categoriesReadable() && !mod->applyNexusCategoryIfUnset());
  }
  factory.loadCategories();
  CHECK(mod->applyNexusCategoryIfUnset() && mod->primaryCategory() == 10);
  mod->saveMeta();
  CHECK(metaValue("PendingNexus", "category").toString() == "10,");
}

void categorySourceChanges()
{
  // Two entries from the same page. Reassigning one must leave the other
  // discoverable, and a manual category refresh must use the new key now.
  auto mod = only("Source", {{"modid", 64532}, {"nexusCategory", 42}, {"category", "20,"}});
  auto sibling = g_core.makeMod(makeFolder("SourceSibling", {{"modid", 64532}}));
  OrganizerCore::reindex();
  mod->setNexusID(80455);
  CHECK(mod->getNexusCategory() == 0 && mod->primaryCategory() == 20);
  CHECK(ModInfo::getByModID("SkyrimSE", 64532) == std::vector<ModInfo::Ptr>{sibling});
  CHECK(ModInfo::getByModID("skyrimse", 80455) == std::vector<ModInfo::Ptr>{mod});
  mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
  mod->setNexusCategory(42);
  mod->setGameName("SKYRIMSE");
  CHECK(mod->getNexusCategory() == 42 && !mod->updateNXMInfo());
  mod->setGameName("Oblivion");
  CHECK(mod->getNexusCategory() == 0 && mod->primaryCategory() == 20);
  CHECK(ModInfo::getByModID("SkyrimSE", 80455).empty());
  CHECK(ModInfo::getByModID("oblivion", 80455) == std::vector<ModInfo::Ptr>{mod});
  QObject receiver;
  mi_fakes::calls.clear();
  ModInfo::manualUpdateCheck(&receiver, {{"Oblivion", 80455}});
  CHECK(allCalls() == "updates oblivion 80455");
  CHECK(mod->updateNXMInfo());
  CHECK(allCalls() == "description Oblivion 80455 Oblivion");
  mod->setRepository("Other");
  ModInfo::manualUpdateCheck(&receiver, {{"Oblivion", 80455}});
  CHECK(!mod->updateNXMInfo() && !mod->canBeUpdated());
  CHECK(allCalls().isEmpty());
  mod->setRepository(" ");
  CHECK(mod->canBeUpdated());
  mod->setRepository(" nEXus ");
  mod->setGameName("SkyrimSE");
  mod->setNexusID(64532);
  CHECK((ModInfo::getByModID("SkyrimSE", 64532) ==
         std::vector<ModInfo::Ptr>{mod, sibling}));
  auto fresh = only("Replacement", {{"modid", 64532}});
  mod->setNexusID(80455);  // the old pointer no longer owns this index
  CHECK(ModInfo::getByModID("SkyrimSE", 64532) == std::vector<ModInfo::Ptr>{fresh});
  CHECK(ModInfo::getByModID("SkyrimSE", 80455).empty());
}

void descriptionsAndContents()
{
  setFeatures({g_checker, g_content});
  ModInfo::Ptr invalid = only("Invalid");
  CHECK(!invalid->isValid());
  CHECK(has(invalid, ModInfo::FLAG_INVALID));
  CHECK(invalid->getHighlight() == ModInfo::HIGHLIGHT_INVALID);
  CHECK(invalid->getDescription() == "Invalid has no files this game can use");
  setFeatures({g_checker, g_content, g_plugins});
  CHECK(invalid->getDescription().contains("no esp/esm/esl"));
  CHECK(invalid->getContents().empty());
  CHECK(regular(invalid)->isEmpty());
  kit::write(modDir("Invalid") + "/meta.ini", "[General]\n");
  CHECK(regular(invalid)->isEmpty());  // meta.ini alone
  kit::write(modDir("Invalid") + "/plugin.esp");
  CHECK(!regular(invalid)->isEmpty());
  // cached until the mod is told the disk changed
  CHECK(!invalid->isValid());
  invalid->diskContentModified();
  CHECK(invalid->isValid());
  CHECK(invalid->fileTree()->exists("plugin.esp"));
  CHECK((invalid->getContents() == std::set<int>{7}));
  CHECK(invalid->hasContent(7));
  CHECK(!invalid->hasContent(3));
  CHECK(invalid->getHighlight() == ModInfo::HIGHLIGHT_NONE);
  g_core.markPluginSelected(invalid.data());
  CHECK(invalid->getHighlight() == ModInfo::HIGHLIGHT_PLUGIN);
  CHECK(has(invalid, ModInfo::FLAG_PLUGIN_SELECTED));
  QDir().mkpath(modDir("Valid") + "/textures");
  kit::write(modDir("Valid") + "/file.txt");
  CHECK(!regular(only("Valid"))->isEmpty());
  setFeatures({});
  CHECK(only("Invalid")->isValid());  // no checker: everything is
  CHECK(only("Valid")->getContents().empty());

  // archives
  g_settings->setArchiveParsing(true);
  kit::write(modDir("Archives") + "/a.bsa");
  kit::write(modDir("Archives") + "/b.ba2");
  kit::write(modDir("Archives") + "/c.txt");
  ModInfo::Ptr archives = only("Archives");
  CHECK((archives->archives() ==
         QStringList{modDir("Archives") + "/a.bsa", modDir("Archives") + "/b.ba2"}));
  QFile::remove(modDir("Archives") + "/a.bsa");
  CHECK(archives->archives().size() == 2);
  CHECK(archives->archives(true).size() == 1);
  g_settings->setArchiveParsing(false);
  CHECK(only("Archives")->archives().isEmpty());

  // creation times the listing gave, and where the time went
  makeFolder("Timed");
  const QDateTime born = daysAgo(100);
  ModInfoRegular::setKnownCreationTimes({{modDir("Timed"), born}});
  CHECK(only("Timed")->creationTime() == born);
  ModInfoRegular::setKnownCreationTimes({});
  kit::logLines().clear();
  ModInfoRegular::logCreateTimes(3);
  CHECK(kit::logHas("(3 mods)"));
}

// ---------------------------------------------------------------------------------
// Nexus
// ---------------------------------------------------------------------------------
void nexus()
{
  mi_fakes::calls.clear();
  ModInfo::Ptr mod = only("Nexus", {{"modid", 0}, {"version", "1.0"}});
  CHECK(!mod->updateNXMInfo());  // no id
  mod->setNexusID(42);
  CHECK(mod->updateNXMInfo());
  CHECK(allCalls() == "description SkyrimSE 42 SkyrimSE");  // the game, as asked for
  CHECK(mi_fakes::bridges.size() == 1);
  NexusBridge* bridge = mi_fakes::bridges.back();

  QSignalSpy updated(mod.data(), &ModInfo::modDetailsUpdated);
  const auto describe = [&](const QString& status) {
    QVariantMap result{{"description", "from Nexus"}, {"updated_timestamp", 1000000},
                       {"category_id", 42}};
    if (!status.isEmpty()) {
      result["endorsement"] = QVariantMap{{"endorse_status", status}};
    }
    emit bridge->descriptionAvailable("SkyrimSE", 42, QVariant(), result);
  };
  describe("Endorsed");
  CHECK(mod->getNexusDescription() == "from Nexus");
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_TRUE);
  CHECK(mod->getNexusLastModified().toSecsSinceEpoch() == 1000000);
  CHECK(!mod->updateNXMInfo());  // asked less than a day ago
  CHECK(metaValue("Nexus", "nexusDescription").toString() == "from Nexus");
  describe("Undecided");
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_FALSE);
  describe("Undecided");
  describe("");
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_FALSE);
  describe("Abstained");
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_NEVER);
  describe("Endorsed");  // never means never
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_NEVER);
  // a late answer about another game or mod (asked before the source game or the id
  // changed) is left out; Nexus names the game its own way
  const QVariantMap other{{"description", "another mod"}, {"updated_timestamp", 5}};
  emit bridge->descriptionAvailable("oblivion", 42, QVariant("Oblivion"), other);
  emit bridge->descriptionAvailable("skyrimspecialedition", 7, QVariant("SkyrimSE"), other);
  CHECK(mod->getNexusDescription() == "from Nexus");
  CHECK(mod->getNexusLastModified().toSecsSinceEpoch() == 1000000);
  emit bridge->descriptionAvailable("skyrimspecialedition", 42, QVariant("skyrimse"),
                                    QVariantMap{{"description", "from Nexus"},
                                                {"updated_timestamp", 1000000}});
  CHECK(updated.count() == 7);
  CHECK(mod->getNexusCategory() == 42);
  CHECK(metaValue("Nexus", "nexusCategory").toInt() == 42);
  updated.removeLast();
  CHECK(updated.count() == 6);
  CHECK(updated.last().at(0).toBool());

  for (const auto& [status, state] : std::vector<std::pair<QString, EndorsedState>>{
           {"Endorsed", EndorsedState::ENDORSED_TRUE},
           {"Abstained", EndorsedState::ENDORSED_NEVER},
           {"Other", EndorsedState::ENDORSED_FALSE}}) {
    emit bridge->endorsementToggled("SkyrimSE", 42, QVariant(),
                                    QVariantMap{{"status", status}});
    CHECK(mod->endorsedState() == state);
  }
  CHECK(metaValue("Nexus", "endorsed").toInt() == 0);
  emit bridge->trackingToggled("SkyrimSE", 42, QVariant(), true);
  CHECK(mod->trackedState() == TrackedState::TRACKED_TRUE);
  CHECK(metaValue("Nexus", "tracked").toInt() == 1);
  emit bridge->trackingToggled("SkyrimSE", 42, QVariant(), false);
  CHECK(mod->trackedState() == TrackedState::TRACKED_FALSE);

  // asking Nexus to change them
  mi_fakes::calls.clear();
  mod->endorse(false);  // already not endorsed
  mod->endorse(true);
  mod->track(false);  // already not tracked
  mod->track(true);
  CHECK(allCalls() == "endorse SkyrimSE 42 " + mod->version().canonicalString() +
                          " 1 1|track SkyrimSE 42 1 1");

  // a failure is told on the window in front, when there is one
  updated.clear();
  emit bridge->requestFailed("SkyrimSE", 42, 0, QVariant(), 500, "broken");
  CHECK(allCalls().isEmpty());
  CHECK(updated.count() == 1 && !updated.last().at(0).toBool());
  QWidget window;
  window.show();
  window.activateWindow();
  CHECK(QTest::qWaitFor(
      [&] {
        return QApplication::activeWindow() == &window;
      },
      5000));
  emit bridge->requestFailed("SkyrimSE", 42, 0, QVariant(), 500, "broken");
  CHECK(allCalls() == "message broken");
  emit bridge->requestFailed("SkyrimSE", 42, 0, QVariant(1), 500, "too soon");
  CHECK(allCalls().startsWith("message too soon\nNexus will reject endorsements"));
  ModInfo::clear();
}

// ---------------------------------------------------------------------------------
// renaming
// ---------------------------------------------------------------------------------
void renaming()
{
  ModInfo::clear();
  makeFolder("Beta");
  makeFolder("Gamma");
  ModInfo::Ptr beta  = g_core.makeMod(modDir("Beta"));
  ModInfo::Ptr gamma = g_core.makeMod(modDir("Gamma"));
  OrganizerCore::reindex();

  CHECK(!beta->setName("a/b"));
  CHECK(!beta->setName("a\\b"));

  // the new name sorts after the other mod
  CHECK(beta->setName("Zeta"));
  CHECK(beta->name() == "Zeta");
  CHECK(beta->absolutePath() == modDir("Zeta"));
  CHECK(QFileInfo(modDir("Zeta")).isDir() && !QFileInfo::exists(modDir("Beta")));
  CHECK(ModInfo::getIndex("Beta") == UINT_MAX);
  CHECK(ModInfo::getIndex("Gamma") == 0);
  CHECK(ModInfo::getIndex("Zeta") == 1);

  // the case alone, through a name that is free
  makeFolder("Zeta_temp");
  CHECK(beta->setName("ZETA"));
  CHECK(QDir(g_mods).entryList(QDir::Dirs).contains("ZETA"));
  CHECK(QFileInfo(modDir("Zeta_temp")).isDir());

  // the case alone, and the name taken between the two renames (another program):
  // the mod goes back to its name, whole
  {
    kit::write(modDir("ZETA") + "/kept.txt", "k");
    const std::wstring wanted = L"\\zeta";
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR> moves(
        "MoveFileW", L"Qt6Core.dll", FALSE, ERROR_ALREADY_EXISTS,
        [&](LPCWSTR, LPCWSTR to) {
          const std::wstring t = to != nullptr ? to : L"";
          return t.size() >= wanted.size() &&
                 t.compare(t.size() - wanted.size(), wanted.size(), wanted) == 0;
        });
    kit::logLines().clear();
    CHECK(!beta->setName("zeta"));
    CHECK(moves.failed() == 1);
    CHECK(kit::logHas("rename to final name failed"));
    CHECK(beta->name() == "ZETA");
    CHECK(QDir(g_mods).entryList(QDir::Dirs).contains("ZETA"));
    CHECK(kit::read(modDir("ZETA") + "/kept.txt") == "k");
    QFile::remove(modDir("ZETA") + "/kept.txt");
  }

  // a file in use keeps the folder where it is
  {
    Hold held(modDir("ZETA") + "/held.bin");
    CHECK(held.ok());
    CHECK(!beta->setName("zeta"));
    CHECK(beta->name() == "ZETA");
    kit::logLines().clear();
    CHECK(!beta->setName("Other"));
    CHECK(kit::logHas("failed to rename mod Other"));
    CHECK(beta->name() == "ZETA");
  }

  // a mod that isn't indexed yet
  makeFolder("Unindexed");
  ModInfo::Ptr loose = g_core.makeMod(modDir("Unindexed"));
  CHECK(loose->setName("Renamed"));
  CHECK(loose->name() == "Renamed");
  CHECK(loose->absolutePath() == modDir("Renamed"));
  ModInfo::clear();

  // a separator renames like any mod
  makeFolder("One_separator");
  ModInfo::Ptr separator = g_core.makeMod(modDir("One_separator"));
  OrganizerCore::reindex();
  CHECK(separator->setName("Two_separator"));
  CHECK(separator->name() == "Two_separator");
  ModInfo::clear();
}

// ---------------------------------------------------------------------------------
// the other kinds of mod
// ---------------------------------------------------------------------------------
void backupsAndSeparators()
{
  setFeatures({g_checker});
  ModInfo::Ptr backup = only("Old_backup", {{"modid", 3}, {"newestVersion", "5"}});
  CHECK(backup->isBackup() && backup->isRegular());
  CHECK(backup->getFlags().front() == ModInfo::FLAG_BACKUP);
  CHECK(backup->hasFlag(ModInfo::FLAG_BACKUP));
  CHECK(backup->getDescription() == "A backup of a mod");
  CHECK(!backup->updateAvailable() && !backup->updateIgnored() &&
        !backup->downgradeAvailable() && !backup->updateNXMInfo());
  CHECK(backup->alwaysDisabled() && !backup->alwaysEnabled());
  CHECK(!backup->canBeUpdated() && !backup->canBeEnabled());
  CHECK(backup->hasAutomaticPriority());
  backup->setGameName("Oblivion");
  backup->setNexusID(9);
  backup->endorse(true);
  backup->ignoreUpdate(true);
  backup->setNexusFileStatus(3);
  backup->setLastNexusQuery(QDateTime::currentDateTimeUtc());
  backup->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  backup->setNexusLastModified(QDateTime::currentDateTimeUtc());
  backup->setNexusCategory(3);
  backup->addInstalledFile(1, 1);
  CHECK(backup->nexusId() == 3);
  CHECK(!backup->getExpires().isValid());
  CHECK(backup->getIniTweaks().empty());
  CHECK(backup->getNexusFileStatus() == 0);
  CHECK(!backup->getLastNexusQuery().isValid());
  CHECK(!backup->getLastNexusUpdate().isValid());
  CHECK(!backup->getNexusLastModified().isValid());
  CHECK(backup->getNexusDescription().isEmpty());
  CHECK(backup->getNexusCategory() == 0);

  ModInfo::Ptr separator =
      only("Armor_separator", {{"modid", 3}, {"notes", "n"}, {"gameName", "Oblivion"}});
  CHECK(separator->isSeparator() && !separator->isBackup());
  CHECK(separator->isValid());
  CHECK(separator->hasFlag(ModInfo::FLAG_SEPARATOR));
  CHECK(has(separator, ModInfo::FLAG_SEPARATOR));
  CHECK(!has(separator, ModInfo::FLAG_INVALID));
  CHECK(separator->getHighlight() == ModInfo::HIGHLIGHT_CENTER);
  CHECK(separator->getDescription() == "A separator");
  CHECK(separator->name() == "Armor_separator");
  CHECK(!separator->updateAvailable() && !separator->updateIgnored() &&
        !separator->downgradeAvailable() && !separator->updateNXMInfo());
  CHECK(separator->nexusId() == -1);
  CHECK(separator->gameName().isEmpty());
  CHECK(separator->installationFile().isEmpty());
  CHECK(separator->repository().isEmpty());
  separator->setGameName("x");
  separator->setNexusID(1);
  separator->endorse(true);
  separator->ignoreUpdate(true);
  separator->setNexusFileStatus(3);
  separator->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  separator->setLastNexusQuery(QDateTime::currentDateTimeUtc());
  separator->setNexusLastModified(QDateTime::currentDateTimeUtc());
  separator->setNexusCategory(2);
  separator->addInstalledFile(1, 1);
  CHECK(!separator->canBeUpdated() && !separator->canBeEnabled());
  CHECK(!separator->getExpires().isValid());
  CHECK(separator->getIniTweaks().empty());
  CHECK(separator->getNexusFileStatus() == 0);
  CHECK(!separator->getLastNexusUpdate().isValid());
  CHECK(!separator->getLastNexusQuery().isValid());
  CHECK(!separator->getNexusLastModified().isValid());
  CHECK(separator->getNexusCategory() == 0);
  CHECK(!separator->creationTime().isValid());
  CHECK(separator->getNexusDescription().isEmpty());
  ModInfo::clear();
  setFeatures({});
}

// what Overwrite and unmanaged content both ignore
void ignored(const ModInfo::Ptr& mod)
{
  CHECK(!mod->updateAvailable() && !mod->updateIgnored() && !mod->downgradeAvailable() &&
        !mod->updateNXMInfo());
  mod->setCategory(10, true);
  CHECK(!mod->setName("x"));
  mod->setComments("x");
  mod->setNotes("x");
  mod->setGameName("x");
  mod->setNexusID(1);
  mod->setNewestVersion(VersionInfo("2"));
  mod->ignoreUpdate(true);
  mod->setNexusDescription("x");
  mod->setInstallationFile("x");
  mod->addNexusCategory(100);
  mod->setIsEndorsed(true);
  mod->setNeverEndorse();
  mod->setIsTracked(true);
  mod->endorse(true);
  mod->track(true);
  mod->setNexusFileStatus(4);
  mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
  mod->setNexusLastModified(QDateTime::currentDateTimeUtc());
  mod->setNexusCategory(2);
  mod->addInstalledFile(1, 2);
  mod->setRepository("x");
  mod->setColor(QColor(Qt::red));
  mod->setUrl("https://a.com");
  // the version and the primary category are kept by every kind of mod
  mod->setVersion(VersionInfo("3.1"));
  CHECK(mod->version() == VersionInfo("3.1"));
  mod->setPrimaryCategory(10);
  CHECK(mod->primaryCategory() == 10);
  CHECK(mod->getContents().empty());
  mod->clearCaches();
  mod->markConverted(true);
  mod->markValidated(true);
  mod->saveMeta();
  mod->readMeta();
  CHECK(mod->getCategories().empty());
  CHECK(mod->comments().isEmpty());
  CHECK(mod->notes().isEmpty());
  CHECK(mod->gameName().isEmpty());
  CHECK(mod->nexusId() == -1);
  CHECK(!mod->newestVersion().isValid());
  CHECK(!mod->ignoredVersion().isValid());
  CHECK(mod->installationFile().isEmpty());
  CHECK(!mod->converted() && !mod->validated());
  CHECK(!mod->getExpires().isValid());
  CHECK(mod->getIniTweaks().empty());
  CHECK(mod->getNexusFileStatus() == 0);
  CHECK(!mod->getLastNexusUpdate().isValid());
  CHECK(!mod->getLastNexusQuery().isValid());
  CHECK(!mod->getNexusLastModified().isValid());
  CHECK(mod->getNexusDescription().isEmpty());
  CHECK(mod->getNexusCategory() == 0);
  CHECK(mod->installedFiles().empty());
  CHECK(mod->pluginSetting("p", "k", 3).toInt() == 3);
  CHECK(mod->pluginSettings("p").empty());
  CHECK(!mod->setPluginSetting("p", "k", 1));
  CHECK(mod->clearPluginSettings("p").empty());
  CHECK(mod->repository().isEmpty());
  CHECK(!mod->color().isValid());
  CHECK(mod->url().isEmpty());
  CHECK(!mod->hasCustomURL());
  CHECK(mod->parseCustomURL().isEmpty());
  CHECK(mod->trackedState() == TrackedState::TRACKED_FALSE);
  CHECK(mod->endorsedState() == EndorsedState::ENDORSED_NEVER);
  CHECK(mod->alwaysEnabled() && !mod->alwaysDisabled());
  CHECK(!mod->canBeUpdated() && !mod->canBeEnabled());
  CHECK(!mod->isRegular() && !mod->isBackup() && !mod->isSeparator());
  // what ModInfo itself answers for a kind that says nothing else
  CHECK(!mod->ModInfo::isEmpty());
  CHECK(mod->ModInfo::getHighlight() == ModInfo::HIGHLIGHT_NONE);
  CHECK(mod->ModInfo::stealFiles().isEmpty());
  CHECK(mod->ModInfo::getModOverwrite().empty());
  CHECK(mod->ModInfo::getModOverwritten().empty());
  CHECK(mod->ModInfo::getModArchiveOverwrite().empty());
  CHECK(mod->ModInfo::getModArchiveOverwritten().empty());
  CHECK(mod->ModInfo::getModArchiveLooseOverwrite().empty());
  CHECK(mod->ModInfo::getModArchiveLooseOverwritten().empty());
  CHECK(mod->ModInfo::getConflictingModCount() == 0);
  mod->ModInfo::clearCaches();
}

void overwriteAndForeign()
{
  ModInfo::clear();
  ModInfo::Ptr overwrite = g_core.makeOverwrite();
  const QString folder   = g_settings->paths().overwrite();
  CHECK(overwrite->isOverwrite() && overwrite->name() == "Overwrite");
  CHECK(overwrite->hasFlag(ModInfo::FLAG_OVERWRITE));
  CHECK(overwrite->hasAutomaticPriority());
  CHECK(overwrite->absolutePath() == folder);
  CHECK(!overwrite->creationTime().isValid());
  CHECK(overwrite->getDescription().startsWith("Files that games and tools"));
  QDir(folder).removeRecursively();
  QDir().mkpath(folder);
  auto asOverwrite = overwrite.dynamicCast<ModInfoOverwrite>();
  CHECK(asOverwrite->isEmpty());
  kit::write(folder + "/meta.ini", "[General]\n");
  CHECK(asOverwrite->isEmpty());
  kit::write(folder + "/made.bsa");
  CHECK(!asOverwrite->isEmpty());
  QFile::remove(folder + "/meta.ini");
  CHECK(!asOverwrite->isEmpty());
  CHECK((overwrite->archives() == QStringList{folder + "/made.bsa"}));
  setFeatures({});
  CHECK(overwrite->getHighlight() ==
        (ModInfo::HIGHLIGHT_IMPORTANT | ModInfo::HIGHLIGHT_CENTER));
  CHECK((overwrite->getFlags() == std::vector<ModInfo::EFlag>{ModInfo::FLAG_OVERWRITE}));
  CHECK((overwrite->getConflictFlags() ==
         std::vector<ModInfo::EConflictFlag>{ModInfo::FLAG_OVERWRITE_CONFLICT}));
  g_core.markPluginSelected(overwrite.data());
  CHECK(has(overwrite, ModInfo::FLAG_PLUGIN_SELECTED));
  CHECK(overwrite->getHighlight() &
        static_cast<int>(ModInfo::HIGHLIGHT_PLUGIN));
  setFeatures({g_checker});
  overwrite->diskContentModified();
  CHECK(overwrite->getHighlight() & ModInfo::HIGHLIGHT_INVALID);
  setFeatures({});
  ignored(overwrite);

  // unmanaged content: a DLC, a Creation Club file and the rest
  const QString data  = g_root + "/game/Data";
  const QString extra = g_root + "/game/Extra";
  kit::write(data + "/Dawn.esm");
  kit::write(extra + "/cc.esl");
  g_game.m_data      = data;
  g_game.m_secondary = {{"Extra", QDir(extra)}};
  ModInfo::Ptr dlc   = g_core.makeForeign("Dawn", data + "/Dawn.esm",
                                          {data + "/Dawn.bsa"}, ModInfo::MOD_DLC);
  CHECK(dlc->isForeign() && dlc->hasFlag(ModInfo::FLAG_FOREIGN));
  CHECK(dlc->name() == "DLC: Dawn" && dlc->internalName() == "DLC: Dawn");
  CHECK(dlc->modType() == ModInfo::MOD_DLC);
  CHECK(dlc->absolutePath() == QDir(data).absolutePath());
  CHECK(dlc->creationTime() == QFileInfo(data + "/Dawn.esm").birthTime());
  CHECK((dlc->archives() == QStringList{data + "/Dawn.bsa"}));
  CHECK((dlc->stealFiles() ==
         QStringList{data + "/Dawn.bsa", data + "/Dawn.esm"}));
  CHECK(!regular(dlc) && !dlc->isEmpty());
  CHECK((dlc->getFlags() == std::vector<ModInfo::EFlag>{ModInfo::FLAG_FOREIGN}));
  CHECK(dlc->getHighlight() == ModInfo::HIGHLIGHT_NONE);
  CHECK(dlc->getDescription().startsWith("This entry stands for game content"));
  g_core.markPluginSelected(dlc.data());
  CHECK(has(dlc, ModInfo::FLAG_PLUGIN_SELECTED));
  CHECK(dlc->getHighlight() == ModInfo::HIGHLIGHT_PLUGIN);
  ignored(dlc);

  ModInfo::Ptr cc = g_core.makeForeign("cc", extra + "/cc.esl", {}, ModInfo::MOD_CC);
  CHECK(cc->name() == "Creation Club: cc");
  CHECK(cc->internalName() == "Creation Club: cc");
  CHECK(cc->absolutePath() == QDir(extra).absolutePath());
  ModInfo::Ptr other =
      g_core.makeForeign("mine", g_root + "/else/mine.esp", {}, ModInfo::MOD_DEFAULT);
  CHECK(other->name() == "Unmanaged: mine");
  CHECK(other->internalName() == "Unmanaged: mine");
  CHECK(other->absolutePath().isEmpty());
  CHECK(other->modType() == ModInfo::MOD_DEFAULT);
  CHECK(overwrite->modType() == ModInfo::MOD_DEFAULT);
  g_game.m_secondary.clear();
  ModInfo::clear();
}

void customUrls()
{
  const auto parsed = [](const QString& url, bool custom) {
    ModInfo::Ptr mod = only("Url", {{"url", url}, {"hasCustomURL", custom}});
    return mod->parseCustomURL();
  };
  CHECK(parsed("https://example.com/page", true).toString() ==
        "https://example.com/page");
  CHECK(parsed("example.com", true).scheme() == "http");
  CHECK(parsed("https://example.com", false).isEmpty());
  CHECK(parsed("", true).isEmpty());
  kit::logLines().clear();
  CHECK(parsed("[", true).isEmpty());
  CHECK(kit::logHas("has an invalid custom URL"));
  CHECK(parsed("file:///C:/Windows/notepad.exe", true).isEmpty());
  CHECK(kit::logHas("is not a web page"));
  CHECK(parsed("\\\\server\\share", true).isEmpty());
  CHECK(parsed("ftp://example.com", true).isEmpty());
  CHECK(parsed("http:relative", true).isEmpty());
  // the page of the new version: a custom URL and no Nexus id
  CHECK(only("O1", {{"modid", 0}, {"url", "https://example.com/p"}})->updatePageOutsideNexus());
  CHECK(!only("O2", {{"modid", 7}, {"url", "https://example.com/p"}})->updatePageOutsideNexus());
  CHECK(!only("O3", {{"modid", 0}})->updatePageOutsideNexus());
  CHECK(!only("O4", {{"modid", 0}, {"url", "ftp://example.com"}})->updatePageOutsideNexus());
  ModInfo::clear();
}

// ---------------------------------------------------------------------------------
// conflicts
// ---------------------------------------------------------------------------------
struct Tree
{
  DirectoryStats stats;
  DirectoryEntry root{L"data", nullptr, 0};

  FilesOrigin& origin(const wchar_t* name, int priority)
  {
    const QString path = g_root + "/origins/" + QString::fromWCharArray(name);
    return root.createOrigin(name, path.toStdWString(), priority, stats);
  }

  FileEntryPtr file(const wchar_t* name)
  {
    return root.getFileRegister()->createFile(name, &root, stats);
  }

  // order -1: a loose file; else one in an archive
  void add(const FileEntryPtr& file, FilesOrigin& origin, int order = -1)
  {
    FILETIME time = {1, 1};
    file->addOrigin(origin.getID(), time,
                    order < 0 ? std::wstring() : std::to_wstring(order) + L".bsa", order);
    origin.addFile(file->getIndex());
  }
};

using Flags = std::vector<ModInfo::EConflictFlag>;

std::set<unsigned int> indices(std::initializer_list<const char*> mods)
{
  std::set<unsigned int> result;
  for (const char* mod : mods) {
    result.insert(ModInfo::getIndex(mod));
  }
  return result;
}

void conflicts()
{
  ModInfo::clear();
  const QStringList all{"A",     "B",    "C",     "Covered", "Alone", "Hidden",
                        "ArcLo", "ArcHi", "ArcMid", "Looses",  "Empty",  "Absent"};
  for (const QString& name : all) {
    makeFolder(name);
    g_core.makeMod(modDir(name));
  }
  OrganizerCore::reindex();

  g_game.m_secondary = {{"Extra", QDir(g_root + "/extra")},
                        {"NotThere", QDir(g_root + "/none")}};
  Tree tree;
  FilesOrigin& data    = tree.origin(L"data", 0);
  FilesOrigin& extra   = tree.origin(L"Extra", 1);
  FilesOrigin& ghost   = tree.origin(L"Ghost", 2);  // not a mod: the game's folder
  FilesOrigin& above   = tree.origin(L"Above", 20);  // nor is this one
  FilesOrigin& arcLo   = tree.origin(L"ArcLo", 3);
  FilesOrigin& arcMid  = tree.origin(L"ArcMid", 4);
  FilesOrigin& arcHi   = tree.origin(L"ArcHi", 5);
  FilesOrigin& covered = tree.origin(L"Covered", 6);
  FilesOrigin& a       = tree.origin(L"A", 7);
  FilesOrigin& b       = tree.origin(L"B", 8);
  FilesOrigin& c       = tree.origin(L"C", 9);
  FilesOrigin& alone   = tree.origin(L"Alone", 10);
  FilesOrigin& hidden  = tree.origin(L"Hidden", 11);
  FilesOrigin& looses  = tree.origin(L"Looses", 12);
  tree.origin(L"Empty", 13);

  // loose: A < B < C
  auto abc = tree.file(L"abc.dds");
  tree.add(abc, a);
  tree.add(abc, b);
  tree.add(abc, c);
  // Covered has nothing of its own
  auto cov = tree.file(L"cov.dds");
  tree.add(cov, covered);
  tree.add(cov, a);
  // over the game's files, and the game's second folder
  auto game = tree.file(L"game.dds");
  tree.add(game, data);
  tree.add(game, alone);
  auto second = tree.file(L"second.dds");
  tree.add(second, extra);
  tree.add(second, alone);
  // the game's files under two mods are skipped
  auto both = tree.file(L"both.dds");
  tree.add(both, data);
  tree.add(both, a);
  tree.add(both, b);
  // an origin that isn't a mod, below and above
  auto under = tree.file(L"under.dds");
  tree.add(under, ghost);
  tree.add(under, b);
  auto ghostly = tree.file(L"ghostly.dds");
  tree.add(ghostly, covered);
  tree.add(ghostly, above);
  // ArcMid has one file of its own
  auto mine = tree.file(L"mine.dds");
  tree.add(mine, arcMid);
  // archives: ArcLo < ArcMid < ArcHi by their order
  auto packed = tree.file(L"packed.dds");
  tree.add(packed, arcLo, 1);
  tree.add(packed, arcMid, 2);
  tree.add(packed, arcHi, 3);
  // a loose file over archived ones, with a loose one in between
  auto mixed = tree.file(L"mixed.dds");
  tree.add(mixed, arcLo, 1);
  tree.add(mixed, arcMid);
  tree.add(mixed, looses);
  auto loose = tree.file(L"loose.dds");
  tree.add(loose, arcHi, 3);
  tree.add(loose, arcMid);
  tree.add(loose, looses);

  // hidden files and a hidden folder take no part
  auto secret = tree.file(L"secret.dds.mohidden");
  tree.add(secret, a);
  tree.add(secret, hidden);
  kit::write(g_root + "/walk/Hidden/folder.mohidden/sub/inside.dds");
  kit::write(g_root + "/walk/Hidden/own.dds");
  tree.root.addFromOrigin(
      L"Hidden", QDir::toNativeSeparators(g_root + "/walk/Hidden").toStdWString(), 11,
      tree.stats);
  tree.root.getFileRegister()->sortOrigins();
  CHECK(hidden.getFiles().size() >= 3);

  g_core.directory = &tree.root;
  const auto mod   = [](const char* name) {
    ModInfo::Ptr result = ModInfo::getByName(name);
    result->clearCaches();
    return result;
  };

  auto A = mod("A");
  CHECK(A->getModOverwrite() == indices({"Covered"}));
  CHECK(A->getModOverwritten() == indices({"B", "C"}));
  CHECK((A->getConflictFlags() == Flags{ModInfo::FLAG_CONFLICT_MIXED}));
  CHECK(A->getConflictingModCount() == 3);
  CHECK(has(A, ModInfo::FLAG_HIDDEN_FILES));

  auto C = mod("C");
  CHECK(C->getModOverwrite() == indices({"A", "B"}));
  CHECK(C->getModOverwritten().empty());
  CHECK((C->getConflictFlags() == Flags{ModInfo::FLAG_CONFLICT_OVERWRITE}));

  auto Covered = mod("Covered");
  CHECK(Covered->getModOverwritten() == indices({"A"}));
  CHECK((Covered->getConflictFlags() == Flags{ModInfo::FLAG_CONFLICT_REDUNDANT}));

  // Alone is only over the game's files
  auto Alone = mod("Alone");
  CHECK(Alone->getConflictFlags().empty());
  CHECK(Alone->getConflictingModCount() == 0);

  // B overwrites A, is overwritten by C
  CHECK((mod("B")->getConflictFlags() == Flags{ModInfo::FLAG_CONFLICT_MIXED}));

  auto ArcMid = mod("ArcMid");
  CHECK(ArcMid->getModArchiveOverwrite() == indices({"ArcLo"}));
  CHECK(ArcMid->getModArchiveOverwritten() == indices({"ArcHi"}));
  CHECK(ArcMid->getModArchiveLooseOverwrite() == indices({"ArcHi", "ArcLo"}));
  CHECK(ArcMid->getModOverwritten() == indices({"Looses"}));
  CHECK((ArcMid->getConflictFlags() ==
         Flags{ModInfo::FLAG_CONFLICT_OVERWRITTEN,
               ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE,
               ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED}));

  auto ArcHi = mod("ArcHi");
  CHECK(ArcHi->getModArchiveOverwrite() == indices({"ArcLo", "ArcMid"}));
  CHECK(ArcHi->getModArchiveLooseOverwritten() == indices({"ArcMid", "Looses"}));
  CHECK((ArcHi->getConflictFlags() ==
         Flags{ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN,
               ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE}));

  auto ArcLo = mod("ArcLo");
  CHECK(ArcLo->getModArchiveOverwritten() == indices({"ArcHi", "ArcMid"}));
  CHECK(ArcLo->getModArchiveLooseOverwritten() == indices({"ArcMid", "Looses"}));
  CHECK((ArcLo->getConflictFlags() ==
         Flags{ModInfo::FLAG_CONFLICT_REDUNDANT,
               ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN,
               ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN}));

  auto Looses = mod("Looses");
  CHECK(Looses->getModArchiveLooseOverwrite() == indices({"ArcHi", "ArcLo"}));
  CHECK(Looses->getModOverwrite() == indices({"ArcMid"}));

  // one flag each way round for the loose and archived mix
  CHECK((mod("Looses")->getConflictFlags() ==
         Flags{ModInfo::FLAG_CONFLICT_OVERWRITE,
               ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE}));

  auto Hidden = mod("Hidden");
  CHECK(has(Hidden, ModInfo::FLAG_HIDDEN_FILES));
  CHECK(Hidden->getConflictFlags().empty());
  CHECK(!has(mod("C"), ModInfo::FLAG_HIDDEN_FILES));

  // read from the disk, for a disabled mod: hidden files and hidden folders
  auto bare = ModInfo::getByName("Empty");
  const auto* onDisk = dynamic_cast<const ModInfoWithConflictInfo*>(bare.get());
  CHECK(onDisk != nullptr);
  if (onDisk != nullptr) {
    const QString folder = onDisk->absolutePath();
    kit::write(folder + "/textures/shown.dds");
    CHECK(!onDisk->hasHiddenFilesOnDisk());
    kit::write(folder + "/textures/deep/a.dds.mohidden");
    CHECK(onDisk->hasHiddenFilesOnDisk());
    QDir(folder + "/textures/deep").removeRecursively();
    kit::write(folder + "/meshes.MOHIDDEN/b.nif");
    CHECK(onDisk->hasHiddenFilesOnDisk());
    QDir(folder + "/meshes.MOHIDDEN").removeRecursively();
    QDir(folder + "/textures").removeRecursively();
  }

  // no files, and not in the structure at all
  CHECK(mod("Empty")->getConflictFlags().empty());
  CHECK(mod("Absent")->getConflictFlags().empty());
  CHECK(mod("Absent")->getFlags().empty());

  // a loose file over an archived one, and an archived one under a loose one
  Tree two;
  FilesOrigin& low  = two.origin(L"ArcLo", 1);
  FilesOrigin& mid  = two.origin(L"ArcMid", 2);
  FilesOrigin& high = two.origin(L"ArcHi", 3);
  auto one          = two.file(L"one.dds");
  two.add(one, low, 1);
  two.add(one, mid);
  auto next = two.file(L"next.dds");
  two.add(next, mid, 1);
  two.add(next, high);
  two.root.getFileRegister()->sortOrigins();
  g_core.directory = &two.root;
  CHECK((mod("ArcMid")->getConflictFlags() ==
         Flags{ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE,
               ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN}));

  g_core.directory = nullptr;
  g_game.m_secondary.clear();
  ModInfo::clear();
}

// ---------------------------------------------------------------------------------
// the registry
// ---------------------------------------------------------------------------------
void registry()
{
  ModInfo::clear();
  CHECK(ModInfo::getNumMods() == 0);
  CHECK(ModInfo::getByName("nothing") == nullptr);
  bool threw = false;
  try {
    ModInfo::getByIndex(0);
  } catch (const MyException& e) {
    threw = QString(e.what()).contains("invalid mod index");
  }
  CHECK(threw);
  threw = false;
  try {
    ModInfo::getByIndex(UINT_MAX);  // no Overwrite yet
  } catch (const MyException&) {
    threw = true;
  }
  CHECK(threw);
  threw = false;
  try {
    ModInfo::deleteFolder(0);
  } catch (const Exception&) {
    threw = true;
  }
  CHECK(threw);
  threw = false;
  try {
    ModInfo::forgetMod(0);
  } catch (const Exception&) {
    threw = true;
  }
  CHECK(threw);

  // everything in the folder, the unmanaged content and Overwrite
  QDir(g_mods).removeRecursively();
  makeFolder("beta", {{"modid", 5}});
  makeFolder("Alpha", {{"modid", 5}});
  makeFolder("Gamma", {{"modid", 5}, {"gameName", "Oblivion"}});
  makeFolder("Alpha_backup", {{"modid", 5}});
  makeFolder("Part_separator");
  makeFolder(QString::fromLatin1(MOShared::ReplacedModsFolder));
  makeFolder(QString::fromLatin1(MOShared::MergingModsFolder));
  kit::write(g_mods + "/a file.txt");
  const QString data = g_root + "/game/Data";
  auto unmanaged     = std::make_shared<Unmanaged>();
  unmanaged->m_mods  = {"dlc", "cc", "plain"};
  unmanaged->m_files = {{"dlc", data + "/Dawn.esm"},
                        {"cc", data + "/cc.esl"},
                        {"plain", data + "/mine.esp"}};
  g_game.m_data      = data;
  g_game.m_dlc       = {"dawn.esm"};
  g_game.m_cc        = {"CC.esl"};
  setFeatures({unmanaged});
  kit::logLines().clear();
  ModInfo::updateFromDisc(g_mods, g_core, false, 4);
  CHECK(kit::logHas("mods read:"));
  CHECK(unmanaged->m_asked == std::vector<bool>{true});
  QStringList names;
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    names << ModInfo::getByIndex(i)->name();
  }
  CHECK((names == QStringList{"Alpha", "Alpha_backup", "beta", "Creation Club: cc shown",
                              "DLC: dlc shown", "Gamma", "Overwrite", "Part_separator",
                              "Unmanaged: plain shown"}));
  CHECK(ModInfo::getIndex("alpha") == 0);
  CHECK(ModInfo::getByName("BETA")->name() == "beta");
  CHECK(ModInfo::getByName("Alpha_backup")->isBackup());
  CHECK(ModInfo::getByName("Part_separator")->isSeparator());
  CHECK(ModInfo::getByName("DLC: dlc shown")->modType() == ModInfo::MOD_DLC);
  CHECK(ModInfo::getByName("Creation Club: cc shown")->modType() == ModInfo::MOD_CC);
  CHECK(ModInfo::getByName("Unmanaged: plain shown")->modType() == ModInfo::MOD_DEFAULT);
  CHECK(ModInfo::getOverwrite()->isOverwrite());
  CHECK(ModInfo::getByIndex(UINT_MAX) == ModInfo::getOverwrite());
  CHECK(ModInfo::getByModID("skyrimse", 5).size() == 3);
  CHECK(ModInfo::getByModID("Oblivion", 5).size() == 1);
  CHECK(ModInfo::getByModID("SkyrimSE", 6).empty());

  setFeatures({unmanaged});
  ModInfo::updateFromDisc(g_mods, g_core, true, 2);
  CHECK((unmanaged->m_asked == std::vector<bool>{true, false}));
  CHECK(ModInfo::getNumMods() == 9);
  setFeatures({});

  // removing a mod: its folder to the Recycle Bin
  ModInfo::setRemoveForTest(fakeRemove);
  g_removed.clear();
  g_removeWorks = false;
  kit::DialogCloser closer;
  CHECK(!ModInfo::deleteFolder(ModInfo::getIndex("beta")));
  CHECK(closer.closed == 1);
  CHECK(!closer.texts.empty() &&
        closer.texts.back().contains("\"beta\" couldn't be removed"));
  // said no to Windows' own question: no second message
  g_removeAborted = true;
  CHECK(!ModInfo::deleteFolder(ModInfo::getIndex("beta")));
  CHECK(closer.closed == 1);
  CHECK(ModInfo::getNumMods() == 9);
  g_removeWorks   = true;
  g_removeAborted = false;
  g_removed.clear();
  CHECK(ModInfo::deleteFolder(ModInfo::getIndex("beta")));
  CHECK(g_removed == QStringList{"recycle " + modDir("beta")});
  CHECK(!QFileInfo::exists(modDir("beta")));
  // the folder only: the mod is in the list until it is forgotten
  CHECK(ModInfo::getNumMods() == 9);
  CHECK(ModInfo::getIndex("beta") != UINT_MAX);
  ModInfo::forgetMod(ModInfo::getIndex("beta"));
  CHECK(ModInfo::getNumMods() == 8);
  CHECK(ModInfo::getIndex("beta") == UINT_MAX);
  CHECK(ModInfo::getByModID("SkyrimSE", 5).size() == 2);
  // content outside MO2 only leaves the list
  g_removed.clear();
  CHECK(ModInfo::deleteFolder(ModInfo::getIndex("DLC: dlc shown")));
  ModInfo::forgetMod(ModInfo::getIndex("DLC: dlc shown"));
  CHECK(g_removed.isEmpty());
  CHECK(ModInfo::getNumMods() == 7);
  ModInfo::setRemoveForTest(nullptr);

  // folders already gone
  ModInfo::forgetMods({"GAMMA", "Overwrite", "Creation Club: cc shown", "none"});
  CHECK(ModInfo::getNumMods() == 6);
  CHECK(ModInfo::getIndex("Gamma") == UINT_MAX);
  CHECK(ModInfo::getIndex("Overwrite") != UINT_MAX);
  CHECK(ModInfo::getByModID("Oblivion", 5).empty());

  // one folder read again
  CHECK(!ModInfo::updateOneFromDisc(g_mods, "", g_core));
  CHECK(!ModInfo::updateOneFromDisc(
      g_mods, QString::fromLatin1(MOShared::ReplacedModsFolder), g_core));
  CHECK(!ModInfo::updateOneFromDisc(
      g_mods, QString::fromLatin1(MOShared::MergingModsFolder), g_core));
  CHECK(!ModInfo::updateOneFromDisc(g_mods, "Alpha_backup", g_core));
  CHECK(!ModInfo::updateOneFromDisc(g_mods, "Part_separator", g_core));
  CHECK(!ModInfo::updateOneFromDisc(g_mods, "Missing", g_core));
  makeFolder("Overwrite");
  CHECK(!ModInfo::updateOneFromDisc(g_mods, "Overwrite", g_core));

  // read again: what it still had to save goes first
  ModInfo::getByName("Alpha")->setComments("kept");
  const ModInfo::Ptr before = ModInfo::getByName("Alpha");
  CHECK(ModInfo::updateOneFromDisc(g_mods, "Alpha", g_core));
  CHECK(ModInfo::getByName("Alpha") != before);
  CHECK(ModInfo::getNumMods() == 6);
  // a new one, in its place
  makeFolder("Delta", {{"modid", 9}});
  CHECK(ModInfo::updateOneFromDisc(QDir::toNativeSeparators(g_mods), "Delta", g_core));
  CHECK(ModInfo::getNumMods() == 7);
  CHECK(ModInfo::getIndex("Delta") == ModInfo::getIndex("Creation Club: cc shown") + 1);
  CHECK(ModInfo::getByModID("SkyrimSE", 9).size() == 1);
  // one made but not indexed yet is replaced, not listed twice
  makeFolder("Fresh");
  g_core.makeMod(modDir("Fresh"));
  CHECK(ModInfo::updateOneFromDisc(g_mods, "Fresh", g_core));
  CHECK(ModInfo::getNumMods() == 8);
  ModInfo::clear();
}

void updateChecks()
{
  ModInfo::clear();
  Game weird;
  weird.m_short = "Weird";
  weird.m_nexus = "";
  weird.m_name  = "Weird Game";
  g_core.container.games = {nullptr, &g_game, &weird};
  qApp->setProperty("managed_game",
                    QVariant::fromValue(static_cast<IPluginGame*>(&g_game)));

  QDir(g_mods).removeRecursively();
  makeFolder("One", {{"modid", 1}});
  makeFolder("Two", {{"modid", 2}, {"gameName", "Oblivion"}});
  makeFolder("Odd", {{"modid", 3}, {"gameName", "Weird"}});
  makeFolder("None", {{"modid", 0}});
  ModInfo::updateFromDisc(g_mods, g_core, true, 1);
  const auto one = ModInfo::getByName("One");
  const auto two = ModInfo::getByName("Two");
  const auto odd = ModInfo::getByName("Odd");
  QObject receiver;
  PluginContainer* container = &g_core.container;

  // never checked: each mod on its own
  mi_fakes::calls.clear();
  kit::logLines().clear();
  CHECK(ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(kit::logHas("Weird Game, but this game is not a valid Nexus source", false));
  CHECK(kit::logHas("haven't been checked within the last month"));
  CHECK(allCalls() == "updates oblivion 2|updates skyrimse 1|updates weird 3");

  const auto set = [&](int first, int second) {
    one->setLastNexusUpdate(daysAgo(first));
    two->setLastNexusUpdate(daysAgo(second));
    odd->setLastNexusUpdate(daysAgo(first));
    mi_fakes::calls.clear();
  };
  // some older than a month, others not
  set(2, 45);
  CHECK(ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(allCalls() == "updateInfo oblivion 3 1|updateInfo skyrimse 3 1");
  set(2, 10);
  CHECK(ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(allCalls() == "updateInfo oblivion 3 0|updateInfo skyrimse 3 0");
  set(2, 3);
  CHECK(ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(allCalls() == "updateInfo oblivion 2 0|updateInfo skyrimse 2 0");
  set(0, 0);
  one->setLastNexusUpdate(QDateTime::currentDateTimeUtc().addSecs(-3600));
  two->setLastNexusUpdate(QDateTime::currentDateTimeUtc().addSecs(-3600));
  odd->setLastNexusUpdate(QDateTime::currentDateTimeUtc().addSecs(-3600));
  mi_fakes::calls.clear();
  CHECK(ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(allCalls() == "updateInfo oblivion 1 0|updateInfo skyrimse 1 0");

  // checked moments ago: none of them can be
  one->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  two->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  odd->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
  mi_fakes::calls.clear();
  kit::logLines().clear();
  CHECK(!ModInfo::checkAllForUpdate(container, &receiver));
  CHECK(kit::logHas("All of your mods have been checked recently"));
  CHECK(allCalls().isEmpty());

  // what a bulk answer says changed
  const qint64 changed = daysAgo(1).toSecsSinceEpoch();
  const QVariantList answer{
      QVariantMap{{"mod_id", 1}, {"latest_file_update", changed}},
      QVariantMap{{"mod_id", 2}, {"latest_file_update", changed}}};
  one->setLastNexusUpdate(daysAgo(5));
  auto found = ModInfo::filteredMods("SkyrimSE", answer);
  CHECK(found.size() == 1 && found.count(one));
  one->setLastNexusUpdate(daysAgo(0));
  CHECK(ModInfo::filteredMods("skyrimse", answer).empty());
  // with the old ones too
  two->setLastNexusUpdate(daysAgo(40));
  found = ModInfo::filteredMods("Oblivion", {}, true);
  CHECK(found.size() == 1 && found.count(two));
  // the ones the answer skipped count as checked
  one->setLastNexusUpdate(daysAgo(10));
  ModInfo::getByName("None")->setLastNexusUpdate(daysAgo(10));
  found = ModInfo::filteredMods("SkyrimSE", {}, false, true);
  CHECK(found.empty());
  CHECK(one->getLastNexusUpdate() > daysAgo(1));

  // the mods the user picked
  mi_fakes::calls.clear();
  ModInfo::manualUpdateCheck(&receiver, {{"SkyrimSE", 1},
                                         {"skyrimse", 1},
                                         {"Oblivion", 2},
                                         {"SkyrimSE", 0},
                                         {"SkyrimSE", 77}});
  CHECK(allCalls() == "updates oblivion 2|updates skyrimse 1");
  CHECK(!one->getLastNexusUpdate().isValid());
  kit::logLines().clear();
  ModInfo::manualUpdateCheck(&receiver, {{"SkyrimSE", 0}});
  CHECK(kit::logHas("None of the selected mods can be updated"));
  CHECK(allCalls().isEmpty());

  g_core.container.games.clear();
  ModInfo::clear();
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("modinfo_test");
  g_root = kit::scratch("modinfo");
  g_mods = g_root + "/instance/mods";

  const QString dataPath = g_root + "/categories";
  kit::write(dataPath + "/categories.dat",
             "10|Armor|0\n20|Clothing|10\n30|Weapons|0\n31|Swords|30\n");
  kit::write(dataPath + "/nexuscatmap.dat", "10|Armour|100\n");
  app.setProperty("dataPath", dataPath);
  CategoryFactory::instance().loadCategories();

  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  settings.setArchiveParsing(false);
  g_settings = &settings;
  QDir().mkpath(g_mods);
  QDir().mkpath(settings.paths().overwrite());

  g_core.game = &g_game;
  Tree empty;
  g_core.directory = &empty.root;

  NativeWatcher watcher;
  const std::pair<const char*, void (*)()> tests[] = {
      {"names", names},
      {"readingMeta", readingMeta},
      {"monthAsId", monthAsId},
      {"saving", saving},
      {"updates", updates},
      {"categories", categories},
      {"pluginCategories", pluginCategories},
      {"categoryPersistence", categoryPersistence},
      {"applyUnsetNexusCategory", applyUnsetNexusCategory},
      {"categorySourceChanges", categorySourceChanges},
      {"descriptionsAndContents", descriptionsAndContents},
      {"nexus", nexus},
      {"renaming", renaming},
      {"backupsAndSeparators", backupsAndSeparators},
      {"overwriteAndForeign", overwriteAndForeign},
      {"customUrls", customUrls},
      {"registry", registry},
      {"updateChecks", updateChecks},
      {"conflicts", conflicts}};
  for (const auto& [name, test] : tests) {
    std::printf("-- %s\n", name);
    g_core.directory = &empty.root;
    test();
  }
  ModInfo::clear();
  return kit::finish("modinfo_test");
}

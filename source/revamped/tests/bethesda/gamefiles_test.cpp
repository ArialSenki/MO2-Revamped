// MO2 Revamped: tests for the files the Bethesda game plugins write (not shipped):
// the profile's plugin lists, the games' INIs, the invalidation BSA and the saves'
// settings, all in temp folders with a stand-in organizer. The framework and every
// game plugin are compiled in, so the coverage data has all of their lines. Build
// and run: coverage.ps1 -Only own in ..\cpp.
#include "test_common.h"
#include "test_fakes.h"

#include "fault_seam.h"

#include "archives/bsainvalidation.h"
#include "archives/dummybsa.h"
#include "archives/iniarchives.h"
#include "archives/resourcedirsinvalidation.h"
#include "content/unmanagedmods.h"
#include "core/bethesdagame.h"
#include "detection/stores.h"
#include "extender/bethesdaextender.h"
#include "extender/extenderchecks.h"
#include "games/enderal/gameenderal.h"
#include "games/enderalse/gameenderalse.h"
#include "games/fallout3/gamefallout3.h"
#include "games/fallout4/gamefallout4.h"
#include "games/fallout4vr/gamefallout4vr.h"
#include "games/falloutnv/gamefalloutnv.h"
#include "games/morrowind/gamemorrowind.h"
#include "games/morrowind/morrowindplugins.h"
#include "games/morrowind/morrowindsavegame.h"
#include "games/nehrim/gamenehrim.h"
#include "games/oblivion/gameoblivion.h"
#include "games/skyrim/gameskyrim.h"
#include "games/skyrimse/gameskyrimse.h"
#include "games/skyrimvr/gameskyrimvr.h"
#include "games/starfield/gamestarfield.h"
#include "games/starfield/starfieldfeatures.h"
#include "games/ttw/gamettw.h"
#include "ini/inifiles.h"
#include "ini/localsavegames.h"
#include "plugins/asteriskplugins.h"
#include "plugins/filetimeplugins.h"
#include "saves/bethesdasavegame.h"
#include "saves/fallout3save.h"
#include "saves/fallout4save.h"
#include "saves/morrowindsave.h"
#include "saves/skyrimsave.h"
#include "saves/starfieldsave.h"
#include "util/filecache.h"
#include "util/peheader.h"
#include "util/winfolders.h"

#include <dataarchives.h>
#include <gameplugins.h>
#include <igamefeatures.h>
#include <ifiletree.h>
#include <localsavegames.h>
#include <moddatachecker.h>
#include <moddatacontent.h>
#include <savegameinfo.h>
#include <scriptextender.h>
#include <unmanagedmods.h>
#include <isavegame.h>
#include <isavegameinfowidget.h>
#include <imodinterface.h>
#include <imodlist.h>
#include <ipluginlist.h>
#include <iprofile.h>

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>

#include <KnownFolders.h>
#include <ShlObj.h>

#include <zlib.h>

#include <climits>
#include <cstring>

using namespace MOBase;
using namespace mo2r::bethesda;
using uitest::failures;
using uitest::passed;

#define CHECK(x)                                                                 \
  do {                                                                           \
    if (x) {                                                                     \
      ++passed;                                                                  \
    } else {                                                                     \
      ++failures;                                                                \
      std::printf("FAIL line %d: %s\n", __LINE__, #x);                           \
    }                                                                            \
  } while (0)

#define CHECK_EQ(a, b)                                                           \
  do {                                                                           \
    const QString va = (a);                                                      \
    const QString vb = (b);                                                      \
    if (va == vb) {                                                              \
      ++passed;                                                                  \
    } else {                                                                     \
      ++failures;                                                                \
      std::printf("FAIL line %d: %s is \"%s\", not \"%s\"\n", __LINE__, #a,      \
                  qUtf8Printable(va), qUtf8Printable(vb));                       \
    }                                                                            \
  } while (0)

namespace
{

// ---- files

QByteArray read(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

void write(const QString& path, const QByteArray& bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) {
    ++failures;
    std::printf("can't write %s\n", qUtf8Printable(path));
  }
}

void setTime(const QString& path, const QDateTime& when)
{
  QFile f(path);
  CHECK(f.open(QIODevice::ReadWrite) &&
        f.setFileTime(when, QFileDevice::FileModificationTime));
}

// a file another program holds: nobody else can write it, and with share 0 nobody
// can open it at all
class Held
{
public:
  explicit Held(const QString& path, DWORD share = 0)
      : m_Handle(::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                               GENERIC_READ, share, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr))
  {
    CHECK(m_Handle != INVALID_HANDLE_VALUE);
  }
  ~Held()
  {
    if (m_Handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_Handle);
    }
  }
  Held(const Held&)            = delete;
  Held& operator=(const Held&) = delete;

private:
  HANDLE m_Handle;
};

// the shell's copy: done here with CopyFileW, so no window of Windows' can open
int WINAPI copyOnly(SHFILEOPSTRUCTW* op)
{
  if (op->wFunc == FO_COPY && ::CopyFileW(op->pFrom, op->pTo, TRUE)) {
    return 0;
  }
  return ERROR_FILE_NOT_FOUND;
}

// the error boxes a call shows, closed as they come up
QStringList g_boxes;

QStringList takeBoxes()
{
  QStringList out = g_boxes;
  g_boxes.clear();
  return out;
}

// ---- stand-ins

class Profile : public IProfile
{
public:
  QString path;
  bool localSaves    = false;
  bool localSettings = true;
  bool invalidation  = false;

  QString name() const override { return "Default"; }
  QString absolutePath() const override { return path; }
  bool localSavesEnabled() const override { return localSaves; }
  bool localSettingsEnabled() const override { return localSettings; }
  bool invalidationActive(bool*) const override { return invalidation; }
  QString absoluteIniFilePath(QString file) const override { return path + "/" + file; }
};

class Plugins : public IPluginList
{
public:
  QStringList names;
  QHash<QString, PluginStates> states;  // by lower-case name
  QHash<QString, QString> origins;
  QStringList order;  // as setLoadOrder() last got it
  std::function<void()> refreshed;

  void add(const QString& name, PluginStates state = STATE_INACTIVE,
           const QString& origin = "data")
  {
    names.append(name);
    states[name.toLower()] = state;
    origins[name.toLower()] = origin;
  }
  bool active(const QString& name) const { return state(name) == STATE_ACTIVE; }

  QStringList pluginNames() const override { return names; }
  PluginStates state(const QString& name) const override
  {
    return states.value(name.toLower(), STATE_MISSING);
  }
  void setState(const QString& name, PluginStates state) override
  {
    if (states.contains(name.toLower())) {
      states[name.toLower()] = state;
    }
  }
  int priority(const QString& name) const override
  {
    return static_cast<int>(names.indexOf(name));
  }
  bool setPriority(const QString&, int) override { return false; }
  int loadOrder(const QString&) const override { return -1; }
  void setLoadOrder(const QStringList& list) override { order = list; }
  bool isMaster(const QString&) const override { return false; }
  QStringList masters(const QString&) const override { return {}; }
  QString origin(const QString& name) const override
  {
    return origins.value(name.toLower());
  }
  bool onRefreshed(const std::function<void()>& call) override
  {
    refreshed = call;
    return true;
  }
  bool onPluginMoved(const std::function<void(const QString&, int, int)>&) override
  {
    return false;
  }
  bool onPluginStateChanged(
      const std::function<void(const std::map<QString, PluginStates>&)>&) override
  {
    return false;
  }
  bool hasMasterExtension(const QString&) const override { return false; }
  bool hasLightExtension(const QString&) const override { return false; }
  bool isMasterFlagged(const QString&) const override { return false; }
  bool isMediumFlagged(const QString&) const override { return false; }
  bool isLightFlagged(const QString&) const override { return false; }
  bool hasNoRecords(const QString&) const override { return false; }
};

class Mod : public IModInterface
{
public:
  QString folder;
  QString title = "mod";
  QString name() const override { return title; }
  QString absolutePath() const override { return folder; }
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
  std::map<QString, QVariant> pluginSettings(const QString&) const override { return {}; }
};

class Mods : public IModList
{
public:
  QHash<QString, Mod*> mods;
  QStringList byPriority;
  QString displayName(const QString& name) const override { return name; }
  QStringList allMods() const override { return {}; }
  QStringList allModsByProfilePriority(IProfile*) const override { return byPriority; }
  IModInterface* getMod(const QString& name) const override { return mods.value(name); }
  bool removeMod(IModInterface*) override { return false; }
  IModInterface* renameMod(IModInterface*, const QString&) override { return nullptr; }
  QHash<QString, ModStates> states;
  ModStates state(const QString& name) const override { return states.value(name); }
  bool setActive(const QString&, bool) override { return false; }
  int setActive(const QStringList&, bool) override { return 0; }
  int priority(const QString&) const override { return 0; }
  bool setPriority(const QString&, int) override { return false; }
  bool onModInstalled(const std::function<void(IModInterface*)>&) override
  {
    return false;
  }
  bool onModRemoved(const std::function<void(QString const&)>&) override
  {
    return false;
  }
  bool onModStateChanged(
      const std::function<void(const std::map<QString, ModStates>&)>&) override
  {
    return false;
  }
  bool onModMoved(const std::function<void(const QString&, int, int)>&) override
  {
    return false;
  }
};

class ManagedGame : public uitest::FakeGame
{
public:
  QStringList primary;
  QString data;
  std::function<QStringList()> primaryFrom;  // set: the primary plugins come from it
  QStringList primaryPlugins() const override { return primaryFrom ? primaryFrom() : primary; }
  QDir dataDirectory() const override { return QDir(data); }
};

// MO2's registry of game features, as the games use it: the last one of a kind wins
class Features : public IGameFeatures
{
public:
  std::vector<std::shared_ptr<GameFeature>> list;
  bool registerFeature(QStringList const&, std::shared_ptr<GameFeature>, int, bool) override
  {
    return false;
  }
  bool registerFeature(IPluginGame*, std::shared_ptr<GameFeature> feature, int,
                       bool) override
  {
    list.push_back(std::move(feature));
    return true;
  }
  bool registerFeature(std::shared_ptr<GameFeature>, int, bool) override { return false; }
  bool unregisterFeature(std::shared_ptr<GameFeature>) override { return false; }

protected:
  std::shared_ptr<GameFeature> gameFeatureImpl(std::type_info const& info) const override
  {
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
      if ((*it)->typeInfo() == info) {
        return *it;
      }
    }
    return nullptr;
  }
  int unregisterFeaturesImpl(std::type_info const&) override { return 0; }
};

class Organizer : public uitest::FakeOrganizer
{
public:
  mutable Profile prof;
  mutable Plugins plugins;
  mutable Mods mods;
  mutable Features features;
  ManagedGame managed;
  bool noProfile = false;
  QString profileFolder;
  QString overwrite;
  QHash<QString, QVariant> settings;  // "plugin name/key"
  QStringList files;                  // what findFiles() finds with a filter function
  QStringList found;                  // ... and with name filters
  mutable QString searched;           // the last folder and name filters
  std::function<bool(const QString&)> aboutToRun;
  // set: what findFiles() with name filters finds, from the folder and the filters
  std::function<QStringList(const QString&, const QStringList&)> finder;
  Organizer() { game = &managed; }
  IProfile* profile() const override { return noProfile ? nullptr : &prof; }
  IPluginList* pluginList() const override { return &plugins; }
  IModList* modList() const override { return &mods; }
  IGameFeatures* gameFeatures() const override { return &features; }
  QString profilePath() const override { return profileFolder; }
  QString overwritePath() const override { return overwrite; }
  QVariant pluginSetting(const QString& plugin, const QString& key) const override
  {
    return settings.value(plugin + "/" + key);
  }
  QStringList findFiles(const QString& path, const QStringList& filters) const override
  {
    searched = path + ":" + filters.join('|');
    return finder ? finder(path, filters) : found;
  }
  QStringList findFiles(const QString&,
                        const std::function<bool(const QString&)>& filter) const override
  {
    QStringList out;
    for (const QString& file : files) {
      if (filter(file)) {
        out.append(file);
      }
    }
    return out;
  }
  bool onAboutToRun(const std::function<bool(const QString&)>& call) override
  {
    aboutToRun = call;
    return true;
  }
};

// the user's folders, in the test's own: the game plugins ask Windows for them through
// an import of this program, replaced for the whole run (shell_seam.h)
struct Folders
{
  static inline QString documents;
  static inline QString defaultDocuments;
  static inline QString localAppData;
  static inline QString programData;

  static void under(const QString& root)
  {
    documents        = root + "/Documents";
    defaultDocuments = root + "/DefaultDocuments";
    localAppData     = root + "/Local";
    programData      = root + "/ProgramData";
  }

  static HRESULT WINAPI known(REFKNOWNFOLDERID id, DWORD flags, HANDLE, PWSTR* out)
  {
    QString path;
    if (id == FOLDERID_Documents) {
      path = (flags & KF_FLAG_DEFAULT_PATH) != 0 ? defaultDocuments : documents;
    } else if (id == FOLDERID_LocalAppData) {
      path = localAppData;
    } else if (id == FOLDERID_ProgramData) {
      path = programData;
    }
    *out = nullptr;
    if (path.isEmpty()) {
      return E_FAIL;
    }
    const std::wstring w = QDir::toNativeSeparators(path).toStdWString();
    *out = static_cast<PWSTR>(::CoTaskMemAlloc((w.size() + 1) * sizeof(wchar_t)));
    std::memcpy(*out, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    return S_OK;
  }
};

// empty keys of the test's own for HKEY_LOCAL_MACHINE and HKEY_CURRENT_USER while it
// lives: nothing of the machine's registry is read, and only these volatile keys written
class FakeRegistry
{
public:
  FakeRegistry()
      : m_Root(L"Software\\MO2R-gamefiles-test-" +
               std::to_wstring(::GetCurrentProcessId()))
  {
    m_Machine = key(HKEY_CURRENT_USER, m_Root + L"\\machine");
    m_User    = key(HKEY_CURRENT_USER, m_Root + L"\\user");
    if (m_Machine == nullptr || m_User == nullptr ||
        ::RegOverridePredefKey(HKEY_LOCAL_MACHINE, m_Machine) != ERROR_SUCCESS ||
        ::RegOverridePredefKey(HKEY_CURRENT_USER, m_User) != ERROR_SUCCESS) {
      std::printf("FAIL: the registry can't be stood in for\n");
      std::fflush(stdout);
      std::abort();
    }
  }
  ~FakeRegistry()
  {
    ::RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr);
    ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    ::RegCloseKey(m_Machine);
    ::RegCloseKey(m_User);
    ::RegDeleteTreeW(HKEY_CURRENT_USER, m_Root.c_str());
  }
  FakeRegistry(const FakeRegistry&)            = delete;
  FakeRegistry& operator=(const FakeRegistry&) = delete;

  void machine(const QString& path, const QString& name, const QString& value)
  {
    set(m_Machine, path, name, value);
  }
  void user(const QString& path, const QString& name, const QString& value)
  {
    set(m_User, path, name, value);
  }
  // a value of any type, as the registry holds it
  void userRaw(const QString& path, const QString& name, DWORD type, const QByteArray& bytes)
  {
    const HKEY at = key(m_User, path.toStdWString());
    CHECK(at != nullptr);
    CHECK(::RegSetValueExW(at, name.toStdWString().c_str(), 0, type,
                           reinterpret_cast<const BYTE*>(bytes.constData()),
                           static_cast<DWORD>(bytes.size())) == ERROR_SUCCESS);
    ::RegCloseKey(at);
  }

private:
  static HKEY key(HKEY under, const std::wstring& path)
  {
    HKEY out = nullptr;
    ::RegCreateKeyExW(under, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
                      KEY_ALL_ACCESS, nullptr, &out, nullptr);
    return out;
  }
  static void set(HKEY root, const QString& path, const QString& name, const QString& value)
  {
    const HKEY at = key(root, path.toStdWString());
    CHECK(at != nullptr);
    const std::wstring text = value.toStdWString();
    CHECK(::RegSetValueExW(at, name.toStdWString().c_str(), 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(text.c_str()),
                           static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t))) ==
          ERROR_SUCCESS);
    ::RegCloseKey(at);
  }

  std::wstring m_Root;
  HKEY m_Machine = nullptr;
  HKEY m_User    = nullptr;
};

// the framework's game with its folders where the test puts them (never the user's
// Documents)
class Game : public BethesdaGame
{
public:
  Game(const GameDefinition& definition, const QString& root) : BethesdaGame(definition)
  {
    m_GamePath    = root + "/game";
    m_MyGamesPath = root + "/mygames";
    QDir().mkpath(m_GamePath + "/Data");
    QDir().mkpath(m_MyGamesPath);
  }
};

// ---- definitions: one archive key (Fallout), two keys (Skyrim), and no BSA
// (Fallout 4)

constexpr QStringView FalloutVanilla[] = {u"Fallout - Textures.bsa",
                                          u"Fallout - Meshes.bsa"};
constexpr GameDefinition fallout()
{
  GameDefinition d{};
  d.dataFolder    = u"Data";
  d.localSavesIni = u"fallout.ini";
  d.archives.iniFile                = u"fallout.ini";
  d.archives.listKey                = u"SArchiveList";
  d.archives.maxListLength          = 1024;
  d.archives.vanilla                = FalloutVanilla;
  d.archives.invalidationBsa        = u"Fallout - Invalidation.bsa";
  d.archives.invalidationBsaVersion = 0x68;
  return d;
}
const GameDefinition Fallout = fallout();

constexpr GameDefinition skyrim()
{
  GameDefinition d       = fallout();
  d.archives.listKey2    = u"SResourceArchiveList2";
  d.archives.listKey     = u"SResourceArchiveList";
  d.archives.splitLength = 255;
  d.archives.maxListLength = 256;
  d.archives.invalidationBsa = u"Skyrim - Invalidation.bsa";
  d.localSavesDummy          = u"..\\Other\\__MO_Saves\\";
  return d;
}
const GameDefinition Skyrim = skyrim();

constexpr QStringView Dlc[]            = {u"DLCOne.esm", u"DLCTwo.esm"};
constexpr QStringView Primary[]        = {u"Main.esm", u"DLCOne.esm"};
constexpr ModDisplayName DisplayNames[] = {{u"dlcone", u"The First DLC"}};
constexpr GameDefinition fallout4()
{
  GameDefinition d = fallout();
  d.archives.invalidationBsa = {};
  d.archives.resourceDirsIni = u"Fallout4Custom.ini";
  d.primaryPlugins           = Primary;
  d.dlcPlugins               = Dlc;
  d.ccFile                   = u"Game.ccc";
  d.unmanaged.archiveExtension = u".ba2";
  d.unmanaged.displayNames     = DisplayNames;
  return d;
}
const GameDefinition Fallout4 = fallout4();

QString value(const QString& ini, const QString& key, const QString& section = "Archive")
{
  return iniValue(ini, section, key, "<none>", 1024);
}

// ---- the INI helpers

void testIniFiles(const QString& root)
{
  QDir().mkpath(root);
  const QString ini = root + "/a.ini";
  CHECK_EQ(iniValue(ini, "S", "k", "def"), "def");
  CHECK(setIniValue(ini, "S", "k", "long value"));
  CHECK_EQ(iniValue(ini, "S", "k", "def"), "long value");
  CHECK_EQ(iniValue(ini, "S", "k", "def", 5), "long");
  CHECK(removeIniValue(ini, "S", "k"));
  CHECK_EQ(iniValue(ini, "S", "k", "def"), "def");
  CHECK(!setIniValue(root + "/no folder/a.ini", "S", "k", "v"));

  Profile profile;
  profile.path = root + "/profile";
  CHECK_EQ(profileIniFolder(&profile, root + "/mine"), profile.path);
  profile.localSettings = false;
  CHECK_EQ(profileIniFolder(&profile, root + "/mine"), root + "/mine");

  write(root + "/source/a.ini", "[A]\r\n");
  QDir().mkpath(root + "/copies");
  const QDir copies(root + "/copies");
  copyIfMissing(root + "/source", copies, "a.ini", "b.ini");
  CHECK(read(root + "/copies/b.ini") == "[A]\r\n");
  // what the profile has stays
  write(root + "/copies/b.ini", "mine");
  copyIfMissing(root + "/source", copies, "a.ini", "b.ini");
  CHECK(read(root + "/copies/b.ini") == "mine");
  // nothing to copy: an empty file
  copyIfMissing(root + "/source", copies, "none.ini", "c.ini");
  CHECK(read(root + "/copies/c.ini") == QByteArray());
  // and no folder to put it in: only a warning
  copyIfMissing(root + "/source", QDir(root + "/no folder"), "none.ini", "d.ini");
  CHECK(!QFile::exists(root + "/no folder/d.ini"));
}

// ---- archive lists

void testArchiveLists(const QString& root)
{
  Game game(Fallout, root);
  Profile profile;
  profile.path = root + "/profile";
  QDir().mkpath(profile.path);
  IniDataArchives archives(&game);
  CHECK_EQ(archives.vanillaArchives().join('|'),
           "Fallout - Textures.bsa|Fallout - Meshes.bsa");
  CHECK(archives.archives(&profile).isEmpty());

  const QString ini = profile.path + "/fallout.ini";
  write(ini, "[Archive]\r\nSArchiveList=one.bsa, two.bsa\r\n");
  CHECK_EQ(archives.archives(&profile).join('|'), "one.bsa|two.bsa");
  archives.addArchive(&profile, 0, "first.bsa");
  archives.addArchive(&profile, INT_MAX, "last.bsa");
  archives.addArchive(&profile, 0, "ONE.bsa");  // there already
  CHECK_EQ(value(ini, "SArchiveList"), "first.bsa, one.bsa, two.bsa, last.bsa");
  archives.removeArchive(&profile, "Two.BSA");
  archives.removeArchive(&profile, "absent.bsa");
  CHECK_EQ(value(ini, "SArchiveList"), "first.bsa, one.bsa, last.bsa");

  // an INI another program holds for writing: unchanged
  {
    Held held(ini, FILE_SHARE_READ);
    archives.addArchive(&profile, 0, "held.bsa");
    CHECK_EQ(value(ini, "SArchiveList"), "first.bsa, one.bsa, last.bsa");
  }

  // without the profile's own INIs, the game's
  profile.localSettings = false;
  write(root + "/mygames/fallout.ini", "[Archive]\r\nSArchiveList=mine.bsa\r\n");
  CHECK_EQ(archives.archives(&profile).join('|'), "mine.bsa");
}

// Skyrim: the list goes on in a second key once it is longer than 255
void testTwoArchiveKeys(const QString& root)
{
  Game game(Skyrim, root);
  Profile profile;
  profile.path = root + "/profile";
  QDir().mkpath(profile.path);
  IniDataArchives archives(&game);
  const QString ini = profile.path + "/fallout.ini";
  // the lists Skyrim's own INI has
  const QString first = "Skyrim - Misc.bsa, Skyrim - Shaders.bsa, Skyrim - Textures.bsa, "
                        "Skyrim - Interface.bsa, Skyrim - Animations.bsa, Skyrim - "
                        "Meshes.bsa, Skyrim - Sounds.bsa";
  const QString second = "Skyrim - Voices.bsa, Skyrim - VoicesExtra.bsa";
  write(ini, QString("[Archive]\r\nSResourceArchiveList=%1\r\nSResourceArchiveList2=%2\r\n")
                 .arg(first, second)
                 .toLatin1());
  const QStringList vanilla = archives.archives(&profile);
  CHECK(vanilla.size() == 9);

  // one more, and the whole list still fits in one key: nothing listed twice
  archives.addArchive(&profile, 0, "Skyrim - Invalidation.bsa");
  CHECK_EQ(archives.archives(&profile).join('|'),
           "Skyrim - Invalidation.bsa|" + vanilla.join('|'));
  archives.removeArchive(&profile, "Skyrim - Invalidation.bsa");
  CHECK_EQ(archives.archives(&profile).join('|'), vanilla.join('|'));
  // an archive of the second key goes away for good
  archives.removeArchive(&profile, "Skyrim - VoicesExtra.bsa");
  CHECK(!archives.archives(&profile).contains("Skyrim - VoicesExtra.bsa"));
  CHECK(archives.archives(&profile).size() == 8);

  // longer than 255: split after the last name that fits
  const QString longName = QString(60, 'x') + ".bsa";
  archives.addArchive(&profile, INT_MAX, longName);
  archives.addArchive(&profile, INT_MAX, "y" + longName);
  CHECK(value(ini, "SResourceArchiveList").size() <= 255);
  CHECK(value(ini, "SResourceArchiveList2").endsWith("y" + longName));
  CHECK(archives.archives(&profile).size() == 10);
  CHECK(archives.archives(&profile).removeDuplicates() == 0);

  // a first key that can't be written leaves the second one alone
  write(ini, "[Archive]\r\nSResourceArchiveList=a.bsa\r\nSResourceArchiveList2=b.bsa\r\n");
  {
    Held held(ini, FILE_SHARE_READ);
    archives.removeArchive(&profile, "a.bsa");
    CHECK_EQ(archives.archives(&profile).join('|'), "a.bsa|b.bsa");
  }
  // and one with nothing in its second key doesn't get one
  write(ini, "[Archive]\r\nSResourceArchiveList=a.bsa\r\n");
  archives.addArchive(&profile, INT_MAX, "b.bsa");
  CHECK_EQ(value(ini, "SResourceArchiveList2"), "<none>");
}

// ---- the dummy BSA and BSA invalidation

void testDummyBsa(const QString& root)
{
  const QByteArray bytes = dummyBsa(0x68);
  CHECK(bytes.startsWith(QByteArray("BSA\0\x68\0\0\0\x24\0\0\0", 12)));
  CHECK(bytes.size() == 0x24 + 16 + 1 + 16 + 10 + 4);
  CHECK(dummyBsa(0x67)[4] == '\x67');
  CHECK(bsaHash("") == 0);
  CHECK(bsaHash("DUMMY.DDS") == bsaHash("dummy.dds"));
  CHECK(bsaHash("a\\b.nif") == bsaHash("a/b.nif"));
  CHECK((bsaHash("a.kf") & 0x80) != 0);
  CHECK((bsaHash("a.nif") & 0x8000) != 0);
  CHECK((bsaHash("abcd.wav") & 0x80000000) != 0);
  CHECK((bsaHash("abcd.txt") >> 32) != 0);
  CHECK((bsaHash("abcd") >> 32) == 0);

  CHECK(writeDummyBsa(root + "/x.bsa", 0x68));
  CHECK(read(root + "/x.bsa") == bytes);
  CHECK(!writeDummyBsa(root + "/no folder/x.bsa", 0x68));
}

void testBsaInvalidation(const QString& root)
{
  Game game(Fallout, root);
  Profile profile;
  profile.path         = root + "/profile";
  profile.invalidation = true;
  QDir().mkpath(profile.path);
  IniDataArchives archives(&game);
  DummyBsaInvalidation invalidation(&archives, &game);
  const QString ini = profile.path + "/fallout.ini";
  const QString bsa = root + "/game/Data/Fallout - Invalidation.bsa";
  write(ini, "[Archive]\r\nSArchiveList=one.bsa\r\n");

  CHECK(invalidation.isInvalidationBSA("fallout - invalidation.BSA"));
  CHECK(!invalidation.isInvalidationBSA("one.bsa"));
  CHECK(invalidation.prepareProfile(&profile));
  CHECK_EQ(value(ini, "bInvalidateOlderFiles"), "1");
  CHECK_EQ(value(ini, "SArchiveList"), "Fallout - Invalidation.bsa, one.bsa");
  CHECK_EQ(value(ini, "SInvalidationFile"), "");
  CHECK(read(bsa) == dummyBsa(0x68));
  CHECK(!invalidation.prepareProfile(&profile));
  invalidation.activate(&profile);

  profile.invalidation = false;
  invalidation.deactivate(&profile);
  CHECK_EQ(value(ini, "SArchiveList"), "one.bsa");
  CHECK_EQ(value(ini, "SInvalidationFile"), "ArchiveInvalidation.txt");
  CHECK(!QFile::exists(bsa));
  CHECK(!invalidation.prepareProfile(&profile));

  // an INI that can't be written: reported to the log, the call goes on
  write(ini, "[Archive]\r\nSArchiveList=one.bsa\r\n");
  {
    Held held(ini, FILE_SHARE_READ);
    profile.invalidation = true;
    CHECK(invalidation.prepareProfile(&profile));
    CHECK_EQ(value(ini, "bInvalidateOlderFiles"), "<none>");
    profile.invalidation = false;
    CHECK(invalidation.prepareProfile(&profile));
    CHECK_EQ(value(ini, "SInvalidationFile"), "<none>");
  }
  QFile::remove(bsa);

  // a full drive: no part of the archive is left in Data, where it would be taken
  // for the whole one from then on
  profile.invalidation = true;
  {
    faultseam::FailWrites full(L"Qt6Core.dll", L"Invalidation.bsa");
    CHECK(invalidation.prepareProfile(&profile));
    CHECK(full.failed() > 0);
    CHECK(!QFile::exists(bsa));
  }
  invalidation.prepareProfile(&profile);
  CHECK(read(bsa) == dummyBsa(0x68));

  // no Data folder to write it to
  QDir(root + "/game/Data").removeRecursively();
  CHECK(invalidation.prepareProfile(&profile));
  CHECK(!QFile::exists(bsa));
}

void testResourceDirs(const QString& root)
{
  Game game(Fallout4, root);
  Profile profile;
  profile.path = root + "/profile";
  QDir().mkpath(profile.path);
  ResourceDirsInvalidation invalidation(&game);
  const QString ini = profile.path + "/Fallout4Custom.ini";

  CHECK(!invalidation.isInvalidationBSA("Fallout - Invalidation.bsa"));
  CHECK(!invalidation.prepareProfile(&profile));
  CHECK(!QFile::exists(ini));
  profile.invalidation = true;
  CHECK(invalidation.prepareProfile(&profile));
  CHECK_EQ(value(ini, "bInvalidateOlderFiles"), "1");
  CHECK_EQ(value(ini, "sResourceDataDirsFinal"), "");
  CHECK(!invalidation.prepareProfile(&profile));
  invalidation.activate(&profile);
  invalidation.deactivate(&profile);

  write(ini, "[Archive]\r\nbInvalidateOlderFiles=0\r\n");
  Held held(ini, FILE_SHARE_READ);
  CHECK(invalidation.prepareProfile(&profile));
  CHECK_EQ(value(ini, "bInvalidateOlderFiles"), "0");
}

// ---- local saves

void testLocalSaves(const QString& root)
{
  Game game(Fallout, root);
  Profile profile;
  profile.path = root + "/profile";
  QDir().mkpath(profile.path);
  IniLocalSavegames saves(&game);
  const QString ini   = profile.path + "/fallout.ini";
  const QString kept  = profile.path + "/savepath.ini";
  const QString dummy = "__MO_Saves\\";
  const auto general  = [&](const QString& file, const QString& key) {
    return value(file, key, "General");
  };

  const auto mapping = saves.mappings(QDir(profile.path + "/saves"));
  CHECK(mapping.size() == 1 && mapping[0].isDirectory && mapping[0].createTarget);
  CHECK_EQ(mapping[0].source, profile.path + "/saves");
  CHECK_EQ(mapping[0].destination, root + "/mygames/__MO_Saves");

  // the user's own values, kept and put back
  write(ini, "[General]\r\nsLocalSavePath=Mine\\\r\nbUseMyGamesDirectory=0\r\n");
  CHECK(!saves.prepareProfile(&profile));
  profile.localSaves = true;
  CHECK(saves.prepareProfile(&profile));
  CHECK(QDir(root + "/mygames/__MO_Saves").exists());
  CHECK_EQ(general(ini, "sLocalSavePath"), dummy);
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "1");
  CHECK(!saves.prepareProfile(&profile));
  profile.localSaves = false;
  CHECK(saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "sLocalSavePath"), "Mine\\");
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "0");
  CHECK(!QFile::exists(kept));

  // none of their own: removed again, with the copy or without it
  write(ini, "[General]\r\n");
  profile.localSaves = true;
  CHECK(saves.prepareProfile(&profile));
  profile.localSaves = false;
  CHECK(saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "sLocalSavePath"), "<none>");
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "<none>");
  write(ini, "[General]\r\nbUseMyGamesDirectory=0\r\n");
  profile.localSaves = true;
  CHECK(saves.prepareProfile(&profile));
  profile.localSaves = false;
  CHECK(saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "sLocalSavePath"), "<none>");
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "0");

  // their values can't be put aside: the game's INI keeps them
  write(ini, "[General]\r\nsLocalSavePath=Mine\\\r\n");
  QDir().mkpath(kept);  // a folder where the file would go
  profile.localSaves = true;
  CHECK(!saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "sLocalSavePath"), "Mine\\");
  CHECK(QDir().rmdir(kept));
  write(ini, "[General]\r\nbUseMyGamesDirectory=0\r\n");
  QDir().mkpath(kept);
  CHECK(!saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "0");
  CHECK_EQ(general(ini, "sLocalSavePath"), "<none>");
  CHECK(QDir().rmdir(kept));

  // an INI held while they go back: the copy stays for the next time
  write(ini, "[General]\r\nsLocalSavePath=Mine\\\r\nbUseMyGamesDirectory=0\r\n");
  CHECK(saves.prepareProfile(&profile));
  profile.localSaves = false;
  {
    Held held(ini, FILE_SHARE_READ);
    CHECK(!saves.prepareProfile(&profile));
    CHECK(QFile::exists(kept));
  }
  CHECK(saves.prepareProfile(&profile));
  CHECK_EQ(general(ini, "sLocalSavePath"), "Mine\\");
  CHECK_EQ(general(ini, "bUseMyGamesDirectory"), "0");
  CHECK(!QFile::exists(kept));

  // a game with its own folder for them (Enderal)
  Game other(Skyrim, root + "/other");
  IniLocalSavegames elsewhere(&other);
  CHECK(elsewhere.mappings(QDir(profile.path))[0].destination.endsWith(
      "Other/__MO_Saves"));
}

// ---- plugin lists

const QByteArray Header = "# This file was automatically generated by Mod Organizer.\r\n";

struct Lists
{
  Organizer organizer;
  QString plugins;
  QString loadOrder;

  explicit Lists(const QString& root)
  {
    organizer.prof.path    = root + "/profile";
    organizer.managed.data = root + "/Data";
    organizer.managed.primary = {"Main.esm"};
    QDir().mkpath(organizer.prof.path);
    QDir().mkpath(organizer.managed.data);
    plugins   = organizer.prof.path + "/plugins.txt";
    loadOrder = organizer.prof.path + "/loadorder.txt";
    organizer.plugins.add("Main.esm");
    // by file time: B, then A, then C
    int minute = 0;
    for (const QString name : {"B.esp", "A.esp", "C.esp"}) {
      organizer.plugins.add(name);
      write(root + "/Data/" + name, "x");
      setTime(root + "/Data/" + name,
              QDateTime(QDate(2020, 1, 1), QTime(12, ++minute)));
    }
  }
  Plugins& list() { return organizer.plugins; }
};

void touchNow(const QString& path)
{
  setTime(path, QDateTime::currentDateTime().addSecs(60));
}

void testFileTimeLists(const QString& root)
{
  Lists p(root);
  FileTimeGamePlugins game(&p.organizer);
  CHECK(!game.lightPluginsAreSupported() && !game.mediumPluginsAreSupported());

  // never read: nothing is written
  game.writePluginLists(&p.list());
  CHECK(!QFile::exists(p.plugins) && !QFile::exists(p.loadOrder));

  // no lists: the order from file times, only the game's own active
  CHECK_EQ(game.getLoadOrder().join('|'), "Main.esm|B.esp|A.esp|C.esp");
  game.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|B.esp|A.esp|C.esp");
  CHECK(p.list().active("Main.esm") && !p.list().active("A.esp"));

  p.list().setState("A.esp", IPluginList::STATE_ACTIVE);
  game.writePluginLists(&p.list());
  CHECK(read(p.plugins) == Header + "Main.esm\r\nA.esp\r\n");
  CHECK(read(p.loadOrder) == Header + "Main.esm\r\nB.esp\r\nA.esp\r\nC.esp\r\n");

  // loadorder.txt gives the order, plugins.txt the active ones
  write(p.loadOrder, Header + "C.esp\r\nmain.esm\r\nc.esp\r\nA.esp\r\n");
  write(p.plugins, Header + "C.esp\r\n");
  touchNow(p.loadOrder);
  game.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|C.esp|A.esp");
  CHECK(p.list().active("C.esp") && !p.list().active("A.esp"));

  // only plugins.txt changed since (a tool): the order from the file times, a
  // mod's file from the mod's folder
  Mod mod;
  mod.folder = root + "/mod";
  write(mod.folder + "/C.esp", "x");
  setTime(mod.folder + "/C.esp", QDateTime(QDate(2019, 1, 1), QTime(12, 0)));
  p.organizer.mods.mods["a mod"] = &mod;
  p.list().origins["c.esp"]      = "a mod";
  // two of the same time: by name
  setTime(root + "/Data/B.esp", QDateTime(QDate(2020, 1, 1), QTime(12, 2)));
  setTime(p.loadOrder, QDateTime(QDate(2020, 1, 1), QTime(12, 0)));
  write(p.plugins, Header + "B.esp\r\n");
  touchNow(p.plugins);
  CHECK_EQ(game.getLoadOrder().join('|'), "Main.esm|C.esp|A.esp|B.esp");
  game.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|C.esp|A.esp|B.esp");
  CHECK(p.list().active("B.esp") && !p.list().active("C.esp"));

  // an empty plugins.txt is a broken one
  write(p.plugins, "");
  p.list().setState("B.esp", IPluginList::STATE_ACTIVE);
  game.readPluginLists(&p.list());
  CHECK(!p.list().active("B.esp"));

  // names the code page can't hold: said, and written as an empty line
  if (::GetACP() != CP_UTF8) {
    const QString bad = QString::fromWCharArray(L"\x4E2D\x6587.esp");
    if (::GetACP() != 936 && ::GetACP() != 932 && ::GetACP() != 950) {
      p.list().add(bad, IPluginList::STATE_ACTIVE);
      takeBoxes();
      game.writePluginLists(&p.list());
      CHECK(takeBoxes().size() == 1);
      CHECK(read(p.plugins) == Header + "Main.esm\r\n\r\n");
      p.list().names.removeOne(bad);
    }
  }

  // nothing active, or nothing at all: the files stay as they are
  write(p.plugins, "kept");
  write(p.loadOrder, "kept too");
  Plugins none;
  none.add("A.esp");
  game.writePluginLists(&none);
  CHECK(read(p.plugins) == "kept");
  CHECK(read(p.loadOrder) == Header + "A.esp\r\n");
  write(p.loadOrder, "kept too");
  const Plugins empty;
  game.writePluginLists(&empty);
  CHECK(read(p.loadOrder) == "kept too");

  // Skyrim 2011: loadorder.txt's order even when only plugins.txt changed
  FileTimeGamePlugins skyrim(&p.organizer, true);
  skyrim.readPluginLists(&p.list());
  write(p.loadOrder, Header + "A.esp\r\nB.esp\r\n");
  setTime(p.loadOrder, QDateTime(QDate(2020, 1, 1), QTime(12, 0)));
  write(p.plugins, Header + "A.esp\r\n");
  touchNow(p.plugins);
  skyrim.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|A.esp|B.esp");
  CHECK(p.list().active("A.esp") && !p.list().active("B.esp"));
}

// a list another program holds, or that stops being readable half way, is not
// replaced by what MO2 has without it
template <class GamePluginsType>
void testUnreadableLists(const QString& root, const QByteArray& pluginsText,
                         const char* which)
{
  const QByteArray order = Header + "Main.esm\r\nA.esp\r\nB.esp\r\nC.esp\r\n";
  for (int kind = 0; kind < 4; ++kind) {
    const QString folder = root + "/" + which + QString::number(kind);
    Lists p(folder);
    write(p.plugins, pluginsText);
    write(p.loadOrder, order);
    GamePluginsType game(&p.organizer);
    // what MO2 has when it couldn't read the list: A not active
    const auto check = [&] {
      takeBoxes();
      try {
        game.writePluginLists(&p.list());
        game.writePluginLists(&p.list());
      } catch (const std::exception& e) {
        ++failures;
        std::printf("FAIL %s %d: the save was tried: %s\n", which, kind, e.what());
      }
      CHECK(takeBoxes().size() == 1);  // said once, not at every save
    };
    if (kind < 2) {
      Held held(kind == 0 ? p.plugins : p.loadOrder);
      game.readPluginLists(&p.list());
      check();
    } else if (kind == 2) {
      faultseam::FailReads fail(L"Qt6Core.dll", L"plugins.txt");
      game.readPluginLists(&p.list());
      CHECK(fail.failed() > 0);
      check();
    } else {
      // far too large to be a list
      QFile big(p.plugins);
      CHECK(big.open(QIODevice::ReadWrite) && big.resize(65 * 1024 * 1024));
      big.close();
      game.readPluginLists(&p.list());
      check();
      CHECK(QFileInfo(p.plugins).size() == 65 * 1024 * 1024);
      write(p.plugins, pluginsText);
    }
    CHECK(read(p.plugins) == pluginsText);
    CHECK(read(p.loadOrder) == order);

    // read again once it can be: saved as usual
    game.readPluginLists(&p.list());
    CHECK(p.list().active("A.esp"));
    p.list().setState("B.esp", IPluginList::STATE_ACTIVE);
    takeBoxes();
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().isEmpty());
    CHECK(read(p.plugins) != pluginsText && read(p.plugins).contains("B.esp"));

    // held while MO2 only asks for the order: the states stay
    setTime(p.loadOrder, QDateTime(QDate(2020, 1, 1), QTime(12, 0)));
    touchNow(p.plugins);
    Held held(p.plugins);
    p.list().setState("C.esp", IPluginList::STATE_ACTIVE);
    game.getLoadOrder();
    CHECK(p.list().active("C.esp"));
  }
}

// a file the primary plugins are read from (Skyrim.ccc, the sTestFile lines of an INI)
// that can't be read while the lists are read: they aren't saved over; one that can't
// be read after it changed gives the list it had before
template <class GamePluginsType>
void testUnreadablePrimaryFile(const QString& root, const QByteArray& pluginsText,
                               const char* which)
{
  const QByteArray order = Header + "Main.esm\r\nA.esp\r\nB.esp\r\nC.esp\r\n";
  Lists p(root + "/" + which + "-primary");
  write(p.plugins, pluginsText);
  write(p.loadOrder, order);
  const QString ccc = root + "/" + which + "-primary/Game.ccc";
  write(ccc, "C.esp\r\n");
  FileCache<QStringList> cache;
  p.organizer.managed.primaryFrom = [&] {
    return QStringList{"Main.esm"} +
           cache.getIfRead(ccc, [&]() -> std::optional<QStringList> {
             if (!canBeRead(ccc)) {
               return std::nullopt;
             }
             return QString::fromUtf8(read(ccc)).split("\r\n", Qt::SkipEmptyParts);
           });
  };
  GamePluginsType game(&p.organizer);
  {
    Held held(ccc);
    game.readPluginLists(&p.list());
    takeBoxes();
    game.writePluginLists(&p.list());
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().size() == 1);
  }
  CHECK(read(p.plugins) == pluginsText);
  CHECK(read(p.loadOrder) == order);

  game.readPluginLists(&p.list());
  CHECK_EQ(p.organizer.managed.primaryPlugins().join('|'), "Main.esm|C.esp");
  write(ccc, "C.esp\r\nB.esp\r\n");
  {
    Held held(ccc);
    CHECK_EQ(p.organizer.managed.primaryPlugins().join('|'), "Main.esm|C.esp");
    game.readPluginLists(&p.list());
    takeBoxes();
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().isEmpty());
  }
  CHECK_EQ(p.organizer.managed.primaryPlugins().join('|'), "Main.esm|C.esp|B.esp");
}

// Morrowind's lists (loadorder.txt and the INI's [Game Files]): a loadorder.txt that is
// there and can't be read isn't replaced by the order of the file times, as for the
// other games
void testMorrowindUnreadable(const QString& root)
{
  const QByteArray order = Header + "Main.esm\r\nC.esp\r\nA.esp\r\nB.esp\r\n";
  const QByteArray gameFiles = "[Game Files]\r\nGameFile0=Main.esm\r\nGameFile1=A.esp\r\n";
  for (int kind = 0; kind < 3; ++kind) {
    Lists p(root + "/morrowind" + QString::number(kind));
    const QString ini = p.organizer.prof.path + "/Morrowind.ini";
    write(ini, gameFiles);
    write(p.loadOrder, order);
    MorrowindGamePlugins game(&p.organizer);
    if (kind == 0) {
      Held held(p.loadOrder);
      game.readPluginLists(&p.list());
    } else if (kind == 1) {
      faultseam::FailReads fail(L"Qt6Core.dll", L"loadorder.txt");
      game.readPluginLists(&p.list());
      CHECK(fail.failed() > 0);
    } else {
      QFile big(p.loadOrder);
      CHECK(big.open(QIODevice::ReadWrite) && big.resize(65 * 1024 * 1024));
      big.close();
      game.readPluginLists(&p.list());
    }
    p.list().setState("B.esp", IPluginList::STATE_ACTIVE);
    takeBoxes();
    game.writePluginLists(&p.list());
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().size() == 1);  // said once
    if (kind == 2) {
      CHECK(QFileInfo(p.loadOrder).size() == 65 * 1024 * 1024);
      write(p.loadOrder, order);
    }
    CHECK(read(p.loadOrder) == order);
    CHECK(read(ini) == gameFiles);

    // read again once it can be: its order, and saved as usual
    game.readPluginLists(&p.list());
    CHECK_EQ(p.list().order.join('|'), "Main.esm|C.esp|A.esp|B.esp");
    p.list().setState("B.esp", IPluginList::STATE_ACTIVE);
    takeBoxes();
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().isEmpty());
    CHECK(read(p.loadOrder) != order && read(p.loadOrder).contains("B.esp"));
  }
}

// Starfield: the game's official plugins, kept out of plugins.txt with the blueprint
// plugins the game loads with their own plugin
void testStarfieldPlugins(const QString& root)
{
  StarfieldGame starfield;
  const QStringList primary = starfield.primaryPlugins();
  for (const char* name : {"SFBGS00D.esm", "SFBGS047.esm", "SFBGS050.esm", "ShatteredSpace.esm"}) {
    CHECK(primary.contains(QString::fromLatin1(name), Qt::CaseInsensitive));
  }

  struct PluginsTxtGame : ManagedGame
  {
    LoadOrderMechanism loadOrderMechanism() const override
    {
      return LoadOrderMechanism::PluginsTxt;
    }
  };
  Lists p(root);
  PluginsTxtGame managed;
  managed.primary = p.organizer.managed.primary;
  managed.data    = p.organizer.managed.data;
  p.organizer.game = &managed;
  p.list().add("MyShips.esm", IPluginList::STATE_ACTIVE);
  p.list().add("BlueprintShips-MyShips.esm", IPluginList::STATE_ACTIVE);
  StarfieldGamePlugins lists(&p.organizer);
  lists.readPluginLists(&p.list());
  p.list().setState("MyShips.esm", IPluginList::STATE_ACTIVE);
  p.list().setState("BlueprintShips-MyShips.esm", IPluginList::STATE_ACTIVE);
  lists.writePluginLists(&p.list());
  const QByteArray written = read(p.plugins);
  CHECK(written.contains("*MyShips.esm\r\n"));
  CHECK(!written.contains("BlueprintShips"));
  // loadorder.txt still has every plugin, for the tools that read it
  CHECK(read(p.loadOrder).contains("BlueprintShips-MyShips.esm"));
}

constexpr QStringView FirstActive[] = {u"Main.esm", u"SkyUI.esp"};

class IgnoredPluginsTxt : public AsteriskGamePlugins
{
public:
  using AsteriskGamePlugins::AsteriskGamePlugins;
  bool inUse = false;

protected:
  bool pluginsTxtInUse() const override { return inUse; }
};

void testAsteriskLists(const QString& root)
{
  Lists p(root);
  AsteriskGamePlugins game(&p.organizer, true);
  CHECK(game.lightPluginsAreSupported() && !game.mediumPluginsAreSupported());
  CHECK(AsteriskGamePlugins(&p.organizer, false, true).mediumPluginsAreSupported());

  game.writePluginLists(&p.list());
  CHECK(!QFile::exists(p.plugins) && !QFile::exists(p.loadOrder));

  CHECK_EQ(game.getLoadOrder().join('|'), "Main.esm|A.esp|B.esp|C.esp");
  game.readPluginLists(&p.list());
  CHECK(p.list().active("Main.esm"));

  p.list().setState("A.esp", IPluginList::STATE_ACTIVE);
  game.writePluginLists(&p.list());
  CHECK(read(p.plugins) == Header + "B.esp\r\n*A.esp\r\nC.esp\r\n");
  CHECK(read(p.loadOrder) == Header + "Main.esm\r\nB.esp\r\nA.esp\r\nC.esp\r\n");

  // loadorder.txt's order, plugins.txt's states; not listed: inactive
  write(p.loadOrder, Header + "C.esp\r\nA.esp\r\n");
  write(p.plugins, Header + "Main.esm\r\n*C.esp\r\nA.esp\r\n");
  touchNow(p.loadOrder);
  p.list().setState("B.esp", IPluginList::STATE_ACTIVE);
  game.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|C.esp|A.esp|B.esp");
  CHECK(p.list().active("C.esp") && !p.list().active("A.esp") &&
        !p.list().active("B.esp") && p.list().active("Main.esm"));

  // only plugins.txt changed: its order
  setTime(p.loadOrder, QDateTime(QDate(2020, 1, 1), QTime(12, 0)));
  write(p.plugins, Header + "*B.esp\r\n*A.esp\r\n");
  touchNow(p.plugins);
  CHECK_EQ(game.getLoadOrder().join('|'), "Main.esm|B.esp|A.esp|C.esp");
  game.readPluginLists(&p.list());
  CHECK_EQ(p.list().order.join('|'), "Main.esm|B.esp|A.esp|C.esp");

  // an empty plugins.txt: the states stay
  write(p.plugins, "");
  game.readPluginLists(&p.list());
  CHECK(p.list().active("A.esp"));

  // nothing at all: loadorder.txt stays, plugins.txt gets its header
  write(p.loadOrder, "kept");
  const Plugins empty;
  game.writePluginLists(&empty);
  CHECK(read(p.loadOrder) == "kept");
  CHECK(read(p.plugins) == Header);

  if (::GetACP() != CP_UTF8 && ::GetACP() != 936 && ::GetACP() != 932 &&
      ::GetACP() != 950) {
    p.list().add(QString::fromWCharArray(L"\x4E2D\x6587.esp"));
    takeBoxes();
    game.writePluginLists(&p.list());
    CHECK(takeBoxes().size() == 1);
    p.list().names.removeLast();
  }

  // Enderal SE's lines first
  AsteriskGamePlugins enderal(&p.organizer, true, false, FirstActive);
  enderal.readPluginLists(&p.list());
  enderal.writePluginLists(&p.list());
  CHECK(read(p.plugins).startsWith(Header + "*Main.esm\r\n*SkyUI.esp\r\n"));

  // a game that ignores plugins.txt: neither read nor written
  IgnoredPluginsTxt ignored(&p.organizer, true);
  write(p.plugins, "mine");
  QFile::remove(p.loadOrder);
  p.list().setState("A.esp", IPluginList::STATE_ACTIVE);
  ignored.readPluginLists(&p.list());
  CHECK(p.list().active("A.esp"));
  CHECK_EQ(p.list().order.join('|'), "Main.esm|A.esp|B.esp|C.esp");
  ignored.writePluginLists(&p.list());
  CHECK(read(p.plugins) == "mine");
  CHECK(read(p.loadOrder).startsWith(Header + "Main.esm"));
}

// ---- the plugins MO2 didn't install

void testUnmanaged(const QString& root)
{
  Game game(Fallout4, root);
  const QString data = root + "/game/Data/";
  for (const char* name : {"Main.esm", "DLCOne.esm", "DLCTwo.esm", "ccThing.esl",
                           "Hand [made].esp", "Hand [made] - Main.ba2", "readme.txt",
                           "DLCOne - Textures.ba2"}) {
    write(data + name, "x");
  }
  write(root + "/game/Game.ccc", "ccThing.esl\r\n");
  DataFolderMods mods(&game);
  CHECK_EQ(mods.mods(false).join('|'), "ccThing|DLCOne|DLCTwo|Hand [made]");
  CHECK_EQ(mods.mods(true).join('|'), "ccThing|DLCOne|DLCTwo");
  CHECK_EQ(mods.displayName("DLCOne"), "The First DLC");
  CHECK_EQ(mods.displayName("Hand [made]"), "Hand [made]");
  CHECK_EQ(mods.referenceFile("Hand [made]").fileName(), "Hand [made].esp");
  CHECK(mods.referenceFile("absent").filePath().isEmpty());
  CHECK(mods.secondaryFiles("Hand [made]").size() == 1);
  CHECK(mods.secondaryFiles("DLCOne").first().endsWith("DLCOne - Textures.ba2"));
  // the folder changes: listed again
  ::Sleep(50);
  write(data + "New.esp", "x");
  CHECK(mods.mods(false).contains("New"));

  Game fallout(Fallout, root + "/fallout");
  write(root + "/fallout/game/Data/Mod.bsa", "x");
  CHECK(DataFolderMods(&fallout).secondaryFiles("Mod").size() == 1);
}

#include "gamefiles_games.h"
#include "gamefiles_fixes.h"
#include "gamefiles_saves.h"
#include "gamefiles_detect.h"

}  // namespace

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  shellseam::setFileOperation(&copyOnly);
  ULONG_PTR knownFolders = 0;
  shellseam::replaceImport("SHGetKnownFolderPath", &Folders::known, knownFolders, nullptr);
  QTimer closer;
  QObject::connect(&closer, &QTimer::timeout, [] {
    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      g_boxes.append(box->text());
      box->accept();
    } else if (QWidget* dialog = QApplication::activeModalWidget()) {
      // MO2's question about a read-only INI: let it write
      for (QAbstractButton* button : dialog->findChildren<QAbstractButton*>()) {
        if (button->text().contains("Clear the read-only flag")) {
          g_boxes.append("read-only");
          button->click();
          break;
        }
      }
    }
  });
  closer.start(10);

  QTemporaryDir temp;
  const QString root = QDir::fromNativeSeparators(temp.path());
  Folders::under(root + "/user");
  std::printf("-- %s\n", "testIniFiles");
  testIniFiles(root + "/ini");
  std::printf("-- %s\n", "testArchiveLists");
  testArchiveLists(root + "/archives");
  std::printf("-- %s\n", "testTwoArchiveKeys");
  testTwoArchiveKeys(root + "/two keys");
  std::printf("-- %s\n", "testDummyBsa");
  testDummyBsa(root + "/ini");
  std::printf("-- %s\n", "testBsaInvalidation");
  testBsaInvalidation(root + "/invalidation");
  std::printf("-- %s\n", "testResourceDirs");
  testResourceDirs(root + "/resources");
  std::printf("-- %s\n", "testLocalSaves");
  testLocalSaves(root + "/saves");
  std::printf("-- %s\n", "testFileTimeLists");
  testFileTimeLists(root + "/filetime");
  std::printf("-- %s\n", "testUnreadableLists<FileTimeGamePlugins>");
  testUnreadableLists<FileTimeGamePlugins>(root + "/unreadable",
                                           Header + "Main.esm\r\nA.esp\r\n", "filetime");
  std::printf("-- %s\n", "testAsteriskLists");
  testAsteriskLists(root + "/asterisk");
  struct Starred : AsteriskGamePlugins
  {
    explicit Starred(IOrganizer* o) : AsteriskGamePlugins(o, true) {}
  };
  std::printf("-- %s\n", "testUnreadableLists<Starred>");
  testUnreadableLists<Starred>(root + "/unreadable", Header + "*A.esp\r\nB.esp\r\nC.esp\r\n",
                               "asterisk");
  std::printf("-- %s\n", "testUnreadablePrimaryFile");
  testUnreadablePrimaryFile<FileTimeGamePlugins>(
      root + "/unreadable", Header + "Main.esm\r\nA.esp\r\n", "filetime");
  testUnreadablePrimaryFile<Starred>(root + "/unreadable",
                                     Header + "*A.esp\r\nB.esp\r\nC.esp\r\n", "asterisk");
  std::printf("-- %s\n", "testMorrowindUnreadable");
  testMorrowindUnreadable(root + "/unreadable");
  std::printf("-- %s\n", "testStarfieldPlugins");
  testStarfieldPlugins(root + "/starfield");
  std::printf("-- %s\n", "testUnmanaged");
  testUnmanaged(root + "/unmanaged");
  {
    FakeRegistry registry;
    const auto run = [&root](const char* name, void (*test)(const QString&)) {
      std::printf("-- %s\n", name);
      std::fflush(stdout);
      test(root + "/" + name);
    };
    std::printf("-- testDetection\n");
    testDetection(root + "/detection", registry);
    run("testIdentities", testIdentities);
    run("testShortNames", testShortNames);
    run("testFeatures", testFeatures);
    run("testVariants", testVariants);
    run("testExecutables", testExecutables);
    run("testGameProgram", testGameProgram);
    run("testProfiles", testProfiles);
    run("testPrepareIni", testPrepareIni);
    run("testListSaves", testListSaves);
    run("testCcPlugins", testCcPlugins);
    run("testFallout4Game", testFallout4Game);
    run("testSkyrimSEProblems", testSkyrimSEProblems);
    run("testMemoryPatch", testMemoryPatch);
    run("testStarfieldCcc", testStarfieldCcc);
    run("testStarfieldFolders", testStarfieldFolders);
    run("testStarfieldProblems", testStarfieldProblems);
    run("testStarfieldArchivesAndContent", testStarfieldArchivesAndContent);
    run("testStarfieldCreations", testStarfieldCreations);
    run("testMorrowindLists", testMorrowindLists);
    run("testMorrowindUnwritable", testMorrowindUnwritable);
    run("testMorrowindArchives", testMorrowindArchives);
    run("testMorrowindSaves", testMorrowindSaves);
    testFixes(root + "/fixes");
    run("testDataChecker", testDataChecker);
    run("testContentColumn", testContentColumn);
    run("testExtenderChecks", testExtenderChecks);
    std::printf("-- testWinFolders\n");
    testWinFolders(root + "/winfolders", registry);
    std::printf("-- testStoreFiles\n");
    testStoreFiles(root + "/stores", registry);
    run("testPeHeader", testPeHeader);
    testSaves(root + "/saves of each game");
  }
  return uitest::finish("gamefiles_test");
}

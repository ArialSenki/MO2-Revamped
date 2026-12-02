// MO2 Revamped: tests for instancemanager.cpp (not shipped): an instance's names and identifiers
// (global, the portable one beside the program, named portable ones), reading its ini, setting it
// up against fake game plugins (every way the game, its folder and its edition can be right, wrong
// or missing), changing its game folder (the programs follow), what deleting it lists, and the
// manager: the overrides, the instance saved for this installation (and a legacy one), the
// Elden Ring-only edition, the paths, the instances found on disk, the plugin that fits an
// instance's folder and the unique names. The program's folder (InstanceManager::setApplicationDirectory)
// and the global settings' folder are a folder in the temp folder, and Qt's test mode keeps the
// per-user data folders away from the real ones; nothing is made outside the temp folder.
// Build and run: coverage.ps1 -Only organizer -OnlyTests instancemanager_test
#include "instancemanager.h"

#include "selfupdater.h"
#include "settings.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "testkit.h"
#include "testlog.h"

#include <filesystemutilities.h>
#include <iplugingame.h>
#include <utility.h>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include <windows.h>

#include <functional>
#include <set>

using namespace MOBase;

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
QString g_root;   // the scratch folder
QString g_app;    // the program's folder (portable.txt keeps the global settings in it)
QString g_inst;   // instances that are not under the program's folder

QString clean(const QString& p)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(p)).toLower();
}

bool has(const std::string& text)
{
  return kit::logHas(text, false);
}

// ---- a game plugin

class FakeGame : public IPluginGame
{
public:
  QString m_name;
  QStringList m_variants;
  bool m_installed = false;
  QString m_detected;
  std::set<QString> m_valid;  // folders looksValid() accepts (cleaned, lower case)
  std::function<void()> m_onLooksValid;

  QString m_gamePath, m_variant;
  int m_setGamePath = 0;

  explicit FakeGame(QString name) : m_name(std::move(name)) {}

  void accept(const QString& dir) { m_valid.insert(clean(dir)); }

  QString gameName() const override { return m_name; }
  QStringList gameVariants() const override { return m_variants; }
  bool isInstalled() const override { return m_installed; }
  QDir gameDirectory() const override { return QDir(m_detected); }
  bool looksValid(QDir const& d) const override
  {
    if (m_onLooksValid) {
      m_onLooksValid();
    }
    return m_valid.count(clean(d.path())) > 0;
  }
  void setGamePath(const QString& path) override
  {
    m_gamePath = path;
    ++m_setGamePath;
  }
  void setGameVariant(const QString& v) override { m_variant = v; }

  bool init(MOBase::IOrganizer*) override { return {}; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  QIcon gameIcon() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  QString binaryName() const override { return {}; }
  QString gameShortName() const override { return m_name; }
  int nexusGameID() const override { return 0; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

FakeGame g_skyrim("Skyrim Special Edition");
FakeGame g_fallout("Fallout 4");
FakeGame g_oblivion("Oblivion");
std::vector<IPluginGame*> g_games{&g_skyrim, &g_fallout, &g_oblivion};

// ---- helpers

InstanceManager& mgr()
{
  return InstanceManager::singleton();
}

QString iniOf(const QString& dir)
{
  return dir + "/ModOrganizer.ini";
}

// an instance folder whose ini says this game
QString makeInstance(const QString& dir, const QString& game = {}, const QString& gameDir = {},
                     const QString& edition = {}, const QString& profile = {})
{
  QDir().mkpath(dir);
  Settings s(iniOf(dir));
  if (!game.isEmpty()) {
    s.game().setName(game);
  }
  if (!gameDir.isEmpty()) {
    s.game().setDirectory(gameDir);
  }
  if (!edition.isEmpty()) {
    s.game().setEdition(edition);
  }
  if (!profile.isEmpty()) {
    s.game().setSelectedProfileName(profile);
  }
  s.sync();
  if (!QFileInfo::exists(iniOf(dir))) {
    // nothing was set: Settings writes no file for that
    kit::write(iniOf(dir), "[General]\n");
  }
  return dir;
}

QString globalDir(const QString& name)
{
  return g_app + "/GlobalInstances/" + name;
}

void resetGlobal()
{
  mgr().clearOverrides();
  QFile::remove(g_app + "/MO2-Revamped-Global.ini");
  QFile::remove(g_app + "/EldenRingOnly.ini");
  QFile::remove(g_app + "/eldenring-only.portable");
  QFile::remove(iniOf(g_app));
  QDir(g_app + "/GlobalInstances").removeRecursively();
  QDir(g_app + "/PortableInstances").removeRecursively();
  kit::write(g_app + "/portable.txt", "x");
}

QString pretty(const QString& dir)
{
  QString s = QDir::cleanPath(dir);
  if (!s.endsWith("/")) {
    s += "/";
  }
  return QDir::toNativeSeparators(s);
}

bool listed(const std::vector<Instance::Object>& objects, const QString& path, bool mandatory)
{
  for (const auto& o : objects) {
    if (clean(o.path) == clean(path) && o.mandatoryDelete == mandatory) {
      return true;
    }
  }
  return false;
}

// ---- names and identifiers

void identifiers()
{
  std::printf("-- identifiers\n");
  resetGlobal();

  Instance g(globalDir("Alpha"), false);
  CHECK(g.displayName() == "Alpha");
  CHECK(g.instanceIdentifier() == "Alpha");
  CHECK(g.commandLineIdentifier() == "Alpha");
  CHECK(!g.isPortable());
  CHECK(g.directory() == globalDir("Alpha"));
  CHECK(g.iniPath() == iniOf(globalDir("Alpha")));
  CHECK(g.gamePlugin() == nullptr);
  CHECK(g.gameName().isEmpty() && g.gameDirectory().isEmpty() && g.baseDirectory().isEmpty());

  // the portable instance beside the program
  Instance root(g_app, true);
  CHECK(root.isPortable());
  CHECK(root.displayName() == "Portable");
  CHECK(root.instanceIdentifier().isEmpty());
  CHECK(root.commandLineIdentifier() == "portable/");

  // a named portable one
  Instance named(mgr().portableInstancePath("Beta"), true);
  CHECK(named.displayName() == "Beta");
  CHECK(named.instanceIdentifier() == "portable/Beta");
  CHECK(named.commandLineIdentifier() == "portable/Beta");

  // the profile of the constructor, and what setProfileName() does
  Instance withProfile(globalDir("Alpha"), false, "Mine");
  CHECK(withProfile.profileName() == "Mine");
  CHECK(!withProfile.profileSelectionMissing());
  withProfile.setProfileName("Other");
  CHECK(withProfile.profileName() == "Other");
}

void activeInstance()
{
  std::printf("-- isActive\n");
  resetGlobal();
  makeInstance(globalDir("Alpha"));
  makeInstance(globalDir("Beta"));
  Instance a(globalDir("Alpha"), false);
  Instance b(globalDir("Beta"), false);

  // no instance chosen yet
  CHECK(!a.isActive());
  mgr().setCurrentInstance(a);
  CHECK(a.isActive());
  CHECK(!b.isActive());
  // the folder is compared as a path, not as a string
  Instance sameFolder(QDir::toNativeSeparators(globalDir("Alpha")).toUpper(), false);
  CHECK(sameFolder.isActive());
}

// ---- reading the ini

void readingIni()
{
  std::printf("-- readFromIni\n");
  resetGlobal();

  // no ini at all: nothing is read, the default profile is used and noted
  {
    Instance i(globalDir("Empty"), false);
    CHECK(i.readFromIni());
    CHECK(i.gameName().isEmpty() && i.gameDirectory().isEmpty());
    CHECK(i.profileName() == "Default");
    CHECK(i.profileSelectionMissing());
    CHECK(clean(i.baseDirectory()) == clean(globalDir("Empty")));
  }
  // a complete ini
  {
    const QString d = makeInstance(globalDir("Full"), "Skyrim Special Edition", g_root + "/game",
                                   "Steam", "Profile One");
    Instance i(d, false);
    CHECK(i.readFromIni());
    CHECK(i.gameName() == "Skyrim Special Edition");
    CHECK(clean(i.gameDirectory()) == clean(g_root + "/game"));
    CHECK(i.profileName() == "Profile One");
    CHECK(!i.profileSelectionMissing());
    // read again: what is there is kept
    i.setGame("Other", g_root + "/elsewhere");
    CHECK(i.readFromIni());
    CHECK(i.gameName() == "Other");
    CHECK(clean(i.gameDirectory()) == clean(g_root + "/elsewhere"));
  }
  // a profile from the command line beats the ini's
  {
    Instance i(globalDir("Full"), false, "FromCommandLine");
    CHECK(i.readFromIni());
    CHECK(i.profileName() == "FromCommandLine");
  }
  // an ini that can't be read: a folder is where it should be
  {
    const QString d = globalDir("BadIni");
    QDir().mkpath(iniOf(d));
    Instance i(d, false);
    CHECK(!i.readFromIni());
    CHECK(has("can't read ini"));
    kit::logLines().clear();
    CHECK(i.setup(g_games) == Instance::SetupResults::BadIni);
  }
}

// ---- setting up

void settingUp()
{
  std::printf("-- setup\n");
  resetGlobal();
  for (auto* g : {&g_skyrim, &g_fallout, &g_oblivion}) {
    g->m_valid.clear();
    g->m_variants.clear();
    g->m_installed = false;
    g->m_detected.clear();
    g->m_onLooksValid = nullptr;
    g->m_setGamePath = 0;
    g->m_variant.clear();
  }
  const QString skyrimDir  = g_root + "/games/skyrim";
  const QString falloutDir = g_root + "/games/fallout";
  g_skyrim.accept(skyrimDir);
  g_fallout.accept(falloutDir);

  using R = Instance::SetupResults;

  // everything in order: the plugin takes the folder, the ini gets what was missing
  {
    const QString d = makeInstance(globalDir("Ok"), "skyrim special edition", skyrimDir);
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::Okay);
    CHECK(i.gamePlugin() == &g_skyrim);
    CHECK(clean(g_skyrim.m_gamePath) == clean(skyrimDir));
    Settings s(iniOf(d));
    CHECK(s.game().selectedProfileName() == QString("Default"));
    CHECK(s.game().name() == QString("skyrim special edition"));
    // no variants to choose from: none is written
    CHECK(!s.game().edition().has_value());
  }
  // the folder is not valid any more but the plugin knows where the game is
  {
    g_skyrim.m_installed = true;
    g_skyrim.m_detected  = skyrimDir;
    const QString d = makeInstance(globalDir("Moved"), "Skyrim Special Edition", g_root + "/gone");
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::Okay);
    CHECK(clean(i.gameDirectory()) == clean(skyrimDir));
    CHECK(has("says dir"));
    CHECK(has("taking it"));
    kit::logLines().clear();
  }
  // ...or doesn't
  {
    g_skyrim.m_installed = false;
    const QString d = makeInstance(globalDir("Gone"), "Skyrim Special Edition", g_root + "/gone");
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::GameGone);
    CHECK(has("found no game installation at all"));
    // installed, but where it says isn't valid either
    g_skyrim.m_installed = true;
    g_skyrim.m_detected  = g_root + "/also-gone";
    Instance j(d, false);
    CHECK(j.setup(g_games) == R::GameGone);
    g_skyrim.m_installed = false;
    kit::logLines().clear();
  }
  // no plugin of that name
  {
    const QString d = makeInstance(globalDir("NoPlugin"), "Starfield", g_root + "/games/starfield");
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::PluginGone);
    CHECK(has("game plugin Starfield not found"));
    kit::logLines().clear();
  }
  // the name is missing: a plugin that accepts the folder gives it
  {
    const QString d = makeInstance(globalDir("NoName"), "", falloutDir);
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::Okay);
    CHECK(i.gameName() == "Fallout 4");
    CHECK(i.gamePlugin() == &g_fallout);
    CHECK(has("game name is missing"));
    CHECK(has("found plugin Fallout 4"));
    kit::logLines().clear();
    // no plugin accepts it
    const QString d2 = makeInstance(globalDir("NoName2"), "", g_root + "/games/unknown");
    Instance j(d2, false);
    CHECK(j.setup(g_games) == R::GameGone);
    CHECK(has("no plugins can use dir"));
    kit::logLines().clear();
  }
  // the folder is missing: the folder the plugin detected
  {
    g_fallout.m_installed = true;
    g_fallout.m_detected  = falloutDir;
    const QString d = makeInstance(globalDir("NoDir"), "Fallout 4", "");
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::Okay);
    CHECK(clean(i.gameDirectory()) == clean(falloutDir));
    CHECK(has("game dir is missing"));
    CHECK(has("using auto detected"));
    // the plugin has found no installation
    g_fallout.m_installed = false;
    Instance j(makeInstance(globalDir("NoDir2"), "Fallout 4", ""), false);
    CHECK(j.setup(g_games) == R::GameGone);
    CHECK(has("no game install detected"));
    // no plugin of that name
    Instance k(makeInstance(globalDir("NoDir3"), "Starfield", ""), false);
    CHECK(k.setup(g_games) == R::PluginGone);
    CHECK(has("no plugin matches name"));
    kit::logLines().clear();
  }
  // neither is there
  {
    Instance i(makeInstance(globalDir("NoGame")), false);
    CHECK(i.setup(g_games) == R::IniMissingGame);
    CHECK(has("both game name and dir are missing"));
    kit::logLines().clear();
  }
  // editions
  {
    g_oblivion.accept(g_root + "/games/oblivion");
    g_oblivion.m_variants = {"Steam", "GOG"};
    const QString dir     = g_root + "/games/oblivion";
    // none chosen
    Instance a(makeInstance(globalDir("Var1"), "Oblivion", dir), false);
    CHECK(a.setup(g_games) == R::MissingVariant);
    // the one the user picks goes in the ini
    a.setVariant("gog");
    CHECK(a.setup(g_games) == R::Okay);
    CHECK(g_oblivion.m_variant == "gog");
    Settings s(iniOf(globalDir("Var1")));
    CHECK(s.game().edition() == QString("gog"));
    // an edition the plugin doesn't list any more
    Instance b(makeInstance(globalDir("Var2"), "Oblivion", dir, "Epic"), false);
    CHECK(b.setup(g_games) == R::MissingVariant);
    // a listed one
    Instance c(makeInstance(globalDir("Var3"), "Oblivion", dir, "Steam"), false);
    CHECK(c.setup(g_games) == R::Okay);
    CHECK(g_oblivion.m_variant == "Steam");
    g_oblivion.m_variants.clear();
  }
  // the ini can't be opened when it is updated
  {
    const QString d = makeInstance(globalDir("Late"), "Skyrim Special Edition", skyrimDir);
    g_skyrim.m_onLooksValid = [&] {
      QFile::remove(iniOf(d));
      QDir().mkpath(iniOf(d));
    };
    Instance i(d, false);
    CHECK(i.setup(g_games) == R::Okay);
    CHECK(has("can't open ini"));
    g_skyrim.m_onLooksValid = nullptr;
    kit::logLines().clear();
  }
}

// ---- changing the game folder

void changingGame()
{
  std::printf("-- setGame\n");
  resetGlobal();
  g_oblivion.m_variants.clear();
  const QString oldDir = g_root + "/old/Skyrim";
  const QString newDir = g_root + "/new/Skyrim";
  const QString d      = makeInstance(globalDir("Move"), "Skyrim Special Edition", oldDir);
  {
    Settings s(iniOf(d));
    std::vector<std::map<QString, QVariant>> programs;
    auto program = [&](const QString& title, const QString& binary, const QString& cwd) {
      std::map<QString, QVariant> m;
      m["title"] = title;
      if (!binary.isNull()) {
        m["binary"] = binary;
      }
      if (!cwd.isNull()) {
        m["workingDirectory"] = cwd;
      }
      programs.push_back(m);
    };
    program("inside", oldDir + "/SkyrimSE.exe", oldDir + "/Data");
    program("outside", "C:/Tools/tool.exe", "C:/Tools");
    program("otherdrive", "Z:/other/x.exe", "");
    program("relative", "tools/x.exe", "tools");
    program("nowhere", QString(), QString());
    program("same", oldDir + "/../Skyrim/x.exe", "");
    s.setExecutables(programs);
    s.sync();
  }
  Instance i(d, false);
  CHECK(i.readFromIni());

  g_oblivion.m_variants = {"Steam", "GOG"};
  // another plugin, another folder: the game plugin is told where the game is now (the
  // programs follow it by their path inside the folder), the edition is asked again
  i.setGame("Skyrim Special Edition", newDir, &g_oblivion);
  CHECK(clean(g_oblivion.m_gamePath) == clean(newDir));
  CHECK(clean(i.gameDirectory()) == clean(newDir));
  {
    Settings s(iniOf(d));
    const auto programs = s.executables();
    CHECK(programs.size() == 6);
    auto find = [&](const QString& title) {
      for (const auto& m : programs) {
        if (m.at("title").toString() == title) {
          return m;
        }
      }
      return std::map<QString, QVariant>();
    };
    CHECK(clean(find("inside").at("binary").toString()) == clean(newDir + "/SkyrimSE.exe"));
    CHECK(clean(find("inside").at("workingDirectory").toString()) == clean(newDir + "/Data"));
    CHECK(find("outside").at("binary").toString() == "C:/Tools/tool.exe");
    CHECK(find("otherdrive").at("binary").toString() == "Z:/other/x.exe");
    CHECK(find("relative").at("binary").toString() == "tools/x.exe");
    CHECK(clean(find("same").at("binary").toString()) == clean(newDir + "/x.exe"));
  }
  g_oblivion.m_gamePath.clear();

  // the edition was reset: read again, it stays unset, and setup() asks for it
  Instance again(d, false);
  again.setGame("Skyrim Special Edition", oldDir, nullptr);
  CHECK(clean(again.gameDirectory()) == clean(oldDir));
  Instance reset(makeInstance(globalDir("Move2"), "Oblivion", oldDir, "GOG"), false);
  CHECK(reset.readFromIni());
  reset.setGame("Oblivion", newDir, &g_oblivion);
  CHECK(reset.readFromIni());
  g_oblivion.accept(newDir);
  CHECK(reset.setup(g_games) == Instance::SetupResults::MissingVariant);
  g_oblivion.m_variants.clear();
  g_oblivion.m_gamePath.clear();

  // the same folder (written differently), a first folder, another game or no game plugin: nothing
  // is remapped and nothing is told to the plugin
  const QString before = QString::fromUtf8(kit::read(iniOf(d)));
  Instance same(d, false);
  CHECK(same.readFromIni());
  same.setGame("Skyrim Special Edition", QDir::toNativeSeparators(same.gameDirectory()).toUpper(),
               &g_oblivion);
  CHECK(g_oblivion.m_gamePath.isEmpty());
  Instance first(globalDir("Move3"), false);
  first.setGame("Skyrim Special Edition", newDir, &g_oblivion);
  CHECK(g_oblivion.m_gamePath.isEmpty());
  Instance other(d, false);
  CHECK(other.readFromIni());
  other.setGame("Fallout 4", g_root + "/else", &g_oblivion);
  CHECK(other.gameName() == "Fallout 4");
  Instance noDir(d, false);
  noDir.setGame("Skyrim Special Edition", "", nullptr);
  CHECK(noDir.gameDirectory().isEmpty());
  CHECK(QString::fromUtf8(kit::read(iniOf(d))) == before);

  // a program list that doesn't change is not written again
  {
    const QString d2 = makeInstance(globalDir("Move4"), "Skyrim Special Edition", oldDir);
    {
      Settings s(iniOf(d2));
      std::map<QString, QVariant> m;
      m["title"]  = "tool";
      m["binary"] = "C:/Tools/tool.exe";
      s.setExecutables({m});
      s.sync();
    }
    const QByteArray before2 = kit::read(iniOf(d2));
    Instance i2(d2, false);
    CHECK(i2.readFromIni());
    i2.setGame("Skyrim Special Edition", newDir, nullptr);
    CHECK(kit::read(iniOf(d2)) == before2);
  }

  // the ini can't be read: no programs are remapped
  {
    const QString d3 = globalDir("Move5");
    makeInstance(d3, "Skyrim Special Edition", oldDir);
    Instance i3(d3, false);
    CHECK(i3.readFromIni());
    QFile::remove(iniOf(d3));
    QDir().mkpath(iniOf(d3));
    i3.setGame("Skyrim Special Edition", newDir, nullptr);
    CHECK(clean(i3.gameDirectory()) == clean(newDir));
  }

  // the programs' new paths can't be written
  {
    const QString d4 = makeInstance(globalDir("Move6"), "Skyrim Special Edition", oldDir);
    {
      Settings s(iniOf(d4));
      std::map<QString, QVariant> m;
      m["title"]  = "inside";
      m["binary"] = oldDir + "/x.exe";
      s.setExecutables({m});
      s.sync();
    }
    const std::wstring wide = QDir::toNativeSeparators(iniOf(d4)).toStdWString();
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_READONLY);
    Instance i4(d4, false);
    CHECK(i4.readFromIni());
    i4.setGame("Skyrim Special Edition", newDir, nullptr);
    CHECK(has("could not update executable paths"));
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_NORMAL);
    kit::logLines().clear();
  }
}

// ---- what deleting lists

void deletion()
{
  std::printf("-- objectsForDeletion\n");
  resetGlobal();
  const QString gameFolder = g_root + "/delgame";
  QDir().mkpath(gameFolder);

  // an instance that owns its folder: that folder alone, the paths inside it aren't listed
  {
    const QString d = makeInstance(globalDir("Own"), "Skyrim Special Edition", gameFolder);
    QDir().mkpath(d + "/mods");
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(o.size() == 1);
    CHECK(listed(o, d, true));
    CHECK(o.size() == 1 && o[0].path == pretty(d));
  }
  // paths set elsewhere are listed when they exist (and not as mandatory), the ini goes with the folder
  {
    const QString d      = makeInstance(globalDir("Away"), "Skyrim Special Edition", gameFolder);
    const QString mods   = g_root + "/away/mods";
    const QString dl     = g_root + "/away/downloads-missing";
    const QString inGame = gameFolder + "/mods";
    QDir().mkpath(mods);
    QDir().mkpath(inGame);
    {
      Settings s(iniOf(d));
      s.paths().setMods(mods);
      s.paths().setDownloads(dl);
      s.paths().setCache(inGame);
      s.sync();
    }
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(listed(o, d, true));
    CHECK(listed(o, mods, false));
    CHECK(!listed(o, dl, false));      // doesn't exist
    CHECK(!listed(o, inGame, false));  // inside the game's folder
    CHECK(o.size() == 2);
  }
  // folders that must never be offered: a drive, a share, the game's folder, a folder that holds
  // it or the program's, the user's own folders and what holds them
  {
    const QString d = makeInstance(globalDir("Keep"), "Skyrim Special Edition", gameFolder);
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    {
      Settings s(iniOf(d));
      s.paths().setMods("C:/");
      s.paths().setDownloads(g_root);       // holds the program's folder and the game's
      s.paths().setCache(gameFolder);       // is the game's folder
      s.paths().setProfiles(home);          // a user folder itself
      s.paths().setOverwrite(QDir::cleanPath(home + "/.."));  // holds the user's folders
      s.sync();
    }
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(o.size() == 1);
    CHECK(listed(o, d, true));
  }
  // an ini with no game folder: the one the instance was given counts
  {
    const QString d = makeInstance(globalDir("Keep2"), "Skyrim Special Edition");
    Instance i(d, false);
    i.setGame("Skyrim Special Edition", gameFolder);
    const QString mods  = g_root + "/keep2/mods";
    const QString inside = gameFolder + "/cache";
    QDir().mkpath(mods);
    QDir().mkpath(inside);
    {
      Settings s(iniOf(d));
      s.paths().setMods(mods);
      s.paths().setCache(inside);
      s.sync();
    }
    const auto o = i.objectsForDeletion();
    CHECK(listed(o, mods, false));
    CHECK(!listed(o, inside, false));
  }
  // the instance folder holds the program's folder: it stays, its own paths outside are listed
  {
    const QString d = g_root;
    QFile::remove(iniOf(d));
    makeInstance(d, "Skyrim Special Edition", gameFolder);
    QDir().mkpath(g_root + "/downloads");
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(!listed(o, d, true));
    CHECK(listed(o, g_root + "/downloads", false));
    // its ini is a file of the instance outside any root
    CHECK(listed(o, iniOf(d), true));
    QDir(g_root + "/downloads").removeRecursively();
    QFile::remove(iniOf(d));
  }
  // the portable instance beside the program: the program's folder is never listed, but its
  // paths and its ini are, the ini first
  {
    const QString d = makeInstance(g_app, "Skyrim Special Edition", gameFolder);
    QDir().mkpath(d + "/downloads");
    QDir().mkpath(d + "/logs");
    Instance i(d, true);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(!listed(o, d, true));
    CHECK(listed(o, d + "/downloads", false));
    CHECK(listed(o, d + "/logs", false));
    CHECK(!o.empty() && clean(o.front().path) == clean(iniOf(d)) && o.front().mandatoryDelete);
    QDir(d + "/downloads").removeRecursively();
    QDir(d + "/logs").removeRecursively();
    QFile::remove(iniOf(d));
  }
  // an ini that can't be read: the folder alone, unless it is the program's, a drive or holds it
  {
    auto bad = [&](const QString& dir, bool portable) {
      QDir().mkpath(iniOf(dir));
      Instance i(dir, portable);
      const auto o = i.objectsForDeletion();
      QDir(iniOf(dir)).removeRecursively();
      return o;
    };
    const auto o = bad(mgr().portableInstancePath("Bad"), true);
    CHECK(o.size() == 1 && listed(o, mgr().portableInstancePath("Bad"), true));
    CHECK(has("can't read ini"));
    CHECK(bad(g_app, true).empty());                                 // the program's own
    CHECK(bad(g_root, false).empty());                               // holds the program's folder
    kit::logLines().clear();
  }
  // shares and drives as they are told apart: a path that is an existing folder but a whole
  // drive, or a share, is kept (the instance's paths are put there)
  {
    const QString d = makeInstance(globalDir("Shares"), "Skyrim Special Edition", gameFolder);
    {
      Settings s(iniOf(d));
      s.paths().setMods("C:/");
      s.paths().setDownloads("//localhost/C$");
      s.paths().setCache("//localhost/C$/Windows");
      s.sync();
    }
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(listed(o, d, true));
    CHECK(!listed(o, "C:/", false));
    CHECK(!listed(o, "//localhost/C$", false));
  }
  // folders of another MO2 installation (a copy that kept using the original's mods): a folder
  // whose parent holds a ModOrganizer.ini or ModOrganizer.exe is not offered, nor that folder itself
  {
    const QString orig = g_root + "/origmo2";
    const QString exeOnly = g_root + "/origexe";
    QDir().mkpath(orig + "/mods");
    QDir().mkpath(orig + "/downloads");
    QDir().mkpath(exeOnly + "/profiles");
    kit::write(orig + "/ModOrganizer.ini", "[General]\n");
    kit::write(exeOnly + "/ModOrganizer.exe", "x");
    const QString own = g_root + "/copyown/mods";  // a plain folder elsewhere is still listed
    QDir().mkpath(own);
    const QString d = makeInstance(globalDir("Copy"), "Skyrim Special Edition", gameFolder);
    {
      Settings s(iniOf(d));
      s.paths().setMods(orig + "/mods");
      s.paths().setDownloads(orig + "/downloads");
      s.paths().setProfiles(exeOnly + "/profiles");
      s.paths().setOverwrite(orig);
      s.paths().setCache(own);
      s.sync();
    }
    Instance i(d, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(listed(o, d, true));
    CHECK(!listed(o, orig + "/mods", false));
    CHECK(!listed(o, orig + "/downloads", false));
    CHECK(!listed(o, exeOnly + "/profiles", false));
    CHECK(!listed(o, orig, false));
    CHECK(listed(o, own, false));
    CHECK(o.size() == 2);
  }
  // a folder another known instance also uses is not offered
  {
    const QString shared = g_root + "/sharedmods";
    QDir().mkpath(shared);
    const QString a = makeInstance(globalDir("ShareA"), "Skyrim Special Edition", gameFolder);
    const QString b = makeInstance(globalDir("ShareB"), "Skyrim Special Edition", gameFolder);
    for (const QString& d : {a, b}) {
      Settings s(iniOf(d));
      s.paths().setMods(shared);
      s.sync();
    }
    Instance i(a, false);
    CHECK(i.readFromIni());
    const auto o = i.objectsForDeletion();
    CHECK(listed(o, a, true));
    CHECK(!listed(o, shared, false));
    // once the other one stops using it, it is offered again
    {
      Settings s(iniOf(b));
      s.paths().setMods(globalDir("ShareB") + "/mods");
      s.sync();
    }
    CHECK(listed(i.objectsForDeletion(), shared, false));
    // a folder deep inside another instance's folder, beside an instance whose ini can't be read
    const QString deep = globalDir("ShareB") + "/stash/mods";
    QDir().mkpath(deep);
    QDir().mkpath(iniOf(globalDir("Share0Bad")));
    {
      Settings s(iniOf(a));
      s.paths().setMods(deep);
      s.sync();
    }
    Instance j(a, false);
    CHECK(j.readFromIni());
    CHECK(!listed(j.objectsForDeletion(), deep, false));
    QDir(globalDir("Share0Bad")).removeRecursively();
  }
  // the ordering of two objects
  {
    Instance::Object a("a", true), b("b", false), c("c", true);
    CHECK(a < b);
    CHECK(!(b < a));
    CHECK(!(a < c));
    CHECK(!(b < b));
  }
}

// ---- the manager: paths and the instances found

void paths()
{
  std::printf("-- paths\n");
  resetGlobal();

  CHECK(clean(mgr().portablePath()) == clean(g_app));
  CHECK(clean(mgr().portableInstancesRootPath()) == clean(g_app + "/PortableInstances"));
  CHECK(clean(mgr().isolatedInstancesRootPath()) == clean(g_app + "/IsolatedInstances"));
  CHECK(clean(mgr().portableInstancePath("A:b")) == clean(g_app + "/PortableInstances/" +
                                                           MOBase::sanitizeFileName("A:b")));
  CHECK(clean(mgr().isolatedInstancePath("Elden")) == clean(g_app + "/IsolatedInstances/Elden"));
  CHECK(mgr().iniPath("C:/x").endsWith("/ModOrganizer.ini"));

  // portable.txt: global instances live under the program's folder
  CHECK(mgr().isPortableMode());
  CHECK(clean(mgr().globalInstancesRootPath()) == clean(g_app + "/GlobalInstances"));
  CHECK(clean(mgr().instancePath("Zed")) == clean(g_app + "/GlobalInstances/Zed"));

  // without it and without an instance of the program's own: the user's data folder (Qt's test
  // folder here), under a name of its own, not upstream's
  QFile::remove(g_app + "/portable.txt");
  CHECK(!mgr().isPortableMode());
  const QString root = mgr().globalInstancesRootPath();
  CHECK(root.endsWith("MO2 Revamped/Instances"));
  CHECK(root.contains("/qttest/"));
  CHECK(mgr().globalInstancePaths().empty());
  CHECK(!mgr().hasAnyInstances());
  // an ini of the program's own makes it portable too
  kit::write(iniOf(g_app), "[General]\n");
  CHECK(mgr().isPortableMode());
  CHECK(mgr().portableInstanceExists());
  QFile::remove(iniOf(g_app));
  kit::write(g_app + "/portable.txt", "x");

  // the Elden Ring-only edition
  kit::write(g_app + "/eldenring-only.portable", "x");
  CHECK(mgr().isEldenRingOnlyPortableMode());
  CHECK(mgr().isPortableMode());
  CHECK(!mgr().allowedToChangeInstance());
  CHECK(mgr().globalInstancePaths().empty());
  CHECK(mgr().portableInstancePaths().empty());
  kit::write(iniOf(g_app), "[General]\n");
  makeInstance(mgr().portableInstancePath("Named"));
  CHECK(mgr().portableInstancePaths() == std::vector<QString>{g_app});
  QFile::remove(g_app + "/eldenring-only.portable");
  QFile::remove(iniOf(g_app));
  QDir(g_app + "/PortableInstances").removeRecursively();
  CHECK(mgr().allowedToChangeInstance());

  // the instances found: the global ones that have an ini, the portable ones (the program's own first)
  makeInstance(globalDir("G1"));
  QDir().mkpath(globalDir("NoIni"));
  makeInstance(globalDir("G2"));
  CHECK(mgr().globalInstancePaths().size() == 2);
  CHECK(has("Found INI at path"));
  kit::logLines().clear();
  CHECK(mgr().hasAnyInstances());
  makeInstance(mgr().portableInstancePath("b-two"));
  makeInstance(mgr().portableInstancePath("A-one"));
  QDir().mkpath(mgr().portableInstancePath("NoIniEither"));
  CHECK(!mgr().portableInstanceExists());
  kit::write(iniOf(g_app), "[General]\n");
  const auto portable = mgr().portableInstancePaths();
  CHECK(portable.size() == 3);
  if (portable.size() == 3) {
    CHECK(clean(portable[0]) == clean(g_app));
    CHECK(clean(portable[1]) == clean(mgr().portableInstancePath("A-one")));
    CHECK(clean(portable[2]) == clean(mgr().portableInstancePath("b-two")));
  }
  CHECK(mgr().portableInstanceExists(mgr().portableInstancePath("A-one")));
  CHECK(!mgr().portableInstanceExists(mgr().portableInstancePath("NoIniEither")));
  QFile::remove(iniOf(g_app));
  // only portable ones
  QDir(g_app + "/GlobalInstances").removeRecursively();
  CHECK(mgr().hasAnyInstances());

  // unique names
  const QString parent = g_root + "/unique";
  QDir().mkpath(parent + "/Name");
  QDir().mkpath(parent + "/Name (2)");
  CHECK(mgr().makeUniqueName("Name", parent) == "Name (3)");
  CHECK(mgr().makeUniqueName("Free", parent) == "Free");
  CHECK(mgr().makeUniqueName("Bad:Name", parent) == MOBase::sanitizeFileName("Bad:Name"));
  QDir().mkpath(globalDir("InRoot"));
  CHECK(mgr().makeUniqueName("InRoot") == "InRoot (2)");
}

// ---- the manager: the current instance

void currentInstance()
{
  std::printf("-- currentInstance\n");
  resetGlobal();

  // nothing chosen, nothing there
  CHECK(!mgr().currentInstance());
  CHECK(!mgr().overriddenInstance().has_value());

  // the program's own instance, with no choice made: it is the one
  kit::write(iniOf(g_app), "[General]\n");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->isPortable() && clean(cur->directory()) == clean(g_app));
  }
  QFile::remove(iniOf(g_app));

  // a choice, saved for this installation
  makeInstance(globalDir("Alpha"));
  mgr().setCurrentInstance("Alpha");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && !cur->isPortable() && cur->displayName() == "Alpha");
  }
  // a profile asked on the command line goes to it
  mgr().overrideProfile("Special");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->profileName() == "Special");
  }
  mgr().clearOverrides();

  // the saved one is gone as a global instance: it is not checked (the folder is made when used)
  makeInstance(mgr().portableInstancePath("Named"));
  mgr().setCurrentInstance(Instance(mgr().portableInstancePath("Named"), true));
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->isPortable() && cur->displayName() == "Named");
  }
  // ...a saved portable one that was deleted: the program's own instance if it has one, or none
  QDir(g_app + "/PortableInstances").removeRecursively();
  CHECK(!mgr().currentInstance());
  kit::write(iniOf(g_app), "[General]\n");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && clean(cur->directory()) == clean(g_app));
    CHECK(has("no longer exists; using the local portable instance"));
    kit::logLines().clear();
  }
  // the saved choice "the program's own"
  mgr().setCurrentInstance(Instance(g_app, true));
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && clean(cur->directory()) == clean(g_app));
  }
  QFile::remove(iniOf(g_app));
  CHECK(!mgr().currentInstance());  // the choice is "the program's own" and it is gone

  // the command line: -i names a global one, "portable/", "portable/Name", "" (the program's own)
  makeInstance(mgr().portableInstancePath("Named"));
  mgr().overrideInstance("Alpha");
  CHECK(mgr().overriddenInstance() == QString("Alpha"));
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->displayName() == "Alpha");
  }
  mgr().overrideInstance("portable/Named");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->displayName() == "Named" && cur->isPortable());
  }
  mgr().overrideInstance("portable/Missing");
  CHECK(!mgr().currentInstance());
  mgr().overrideInstance("portable/");
  CHECK(!mgr().currentInstance());
  mgr().overrideInstance("");
  CHECK(!mgr().currentInstance());
  kit::write(iniOf(g_app), "[General]\n");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && clean(cur->directory()) == clean(g_app));
    mgr().overrideInstance("portable/");
    auto cur2 = mgr().currentInstance();
    CHECK(cur2 && clean(cur2->directory()) == clean(g_app));
  }
  // choosing now counts over the command line
  mgr().setCurrentInstance("Alpha");
  CHECK(!mgr().overriddenInstance().has_value());
  mgr().overrideInstance("Alpha");
  mgr().clearCurrentInstance();
  CHECK(!mgr().overriddenInstance().has_value());
  QFile::remove(iniOf(g_app));

  // a choice made by an older version (not saved for this installation yet): taken when the
  // folder is there, and saved for this installation from then on
  resetGlobal();
  makeInstance(globalDir("Legacy"));
  GlobalSettings::setCurrentInstance("Legacy");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->displayName() == "Legacy");
  }
  GlobalSettings::setCurrentInstance("Vanished");
  QDir(globalDir("Legacy")).removeRecursively();
  // the scoped choice made above stays
  CHECK(mgr().currentInstance() != nullptr);
  resetGlobal();
  GlobalSettings::setCurrentInstance("Vanished");
  CHECK(!mgr().currentInstance());

  // the Elden Ring-only edition has its own instance only and keeps what was chosen elsewhere
  resetGlobal();
  kit::write(g_app + "/eldenring-only.portable", "x");
  CHECK(!mgr().currentInstance());
  kit::write(iniOf(g_app), "[General]\n");
  mgr().overrideProfile("ER");
  {
    auto cur = mgr().currentInstance();
    CHECK(cur && cur->isPortable() && cur->profileName() == "ER");
  }
  mgr().setCurrentInstance("Alpha");  // does nothing there
  mgr().clearOverrides();
  CHECK(!QFileInfo::exists(g_app + "/EldenRingOnly.ini"));
  resetGlobal();
}

// ---- the plugin that fits a folder

void pluginForDirectory()
{
  std::printf("-- gamePluginForDirectory\n");
  resetGlobal();
  for (auto* g : {&g_skyrim, &g_fallout, &g_oblivion}) {
    g->m_valid.clear();
    g->m_onLooksValid = nullptr;
  }
  const QString skyrimDir  = g_root + "/pfd/skyrim";
  const QString falloutDir = g_root + "/pfd/fallout";
  g_skyrim.accept(skyrimDir);
  g_fallout.accept(falloutDir);

  // the name in the ini
  {
    const QString d = makeInstance(globalDir("P1"), "fallout 4", g_root + "/not/valid");
    const IPluginGame* g = mgr().gamePluginForDirectory(d, g_games);
    CHECK(g == &g_fallout);
  }
  // the name is not a plugin's: the folder in the ini
  {
    const QString d = makeInstance(globalDir("P2"), "Starfield", skyrimDir);
    CHECK(mgr().gamePluginForDirectory(d, g_games) == &g_skyrim);
    CHECK(has("no plugin has game name 'Starfield'"));
  }
  // no name: the folder in the ini
  {
    const QString d = makeInstance(globalDir("P3"), "", falloutDir);
    CHECK(mgr().gamePluginForDirectory(d, g_games) == &g_fallout);
    CHECK(has("no game name found in ini"));
  }
  // nothing in the ini helps: the instance's own folder, or none
  {
    const QString d = makeInstance(globalDir("P4"), "Starfield", g_root + "/not/valid");
    g_oblivion.accept(d);
    CHECK(mgr().gamePluginForDirectory(d, g_games) == &g_oblivion);
    CHECK(has("no plugin appears to support game directory"));
    CHECK(has("falling back on looksValid check"));
    g_oblivion.m_valid.clear();
    CHECK(mgr().gamePluginForDirectory(d, g_games) == nullptr);
    const QString d2 = makeInstance(globalDir("P5"));
    CHECK(mgr().gamePluginForDirectory(d2, g_games) == nullptr);
    CHECK(has("no game directory found in ini"));
  }
  // an ini that can't be read
  {
    const QString d = globalDir("P6");
    QDir().mkpath(iniOf(d));
    CHECK(mgr().gamePluginForDirectory(d, g_games) == nullptr);
    CHECK(has("failed to load settings from"));
  }
  kit::logLines().clear();
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("instancemanager_test");
  g_root = kit::scratch("instancemanager");
  g_app  = g_root + "/app";
  g_inst = g_root + "/inst";
  QDir().mkpath(g_app);
  QDir().mkpath(g_inst);
  kit::write(g_app + "/portable.txt", "x");
  InstanceManager::setApplicationDirectory(g_app);
  GlobalSettings::setApplicationDirectory(g_app);

  identifiers();
  activeInstance();
  readingIni();
  settingUp();
  changingGame();
  deletion();
  paths();
  currentInstance();
  pluginForDirectory();
  return kit::finish("instancemanager_test");
}

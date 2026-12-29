// MO2 Revamped: tests for the list of programs MO2 starts (executableslist.cpp, not
// shipped): one program's fields and flags, the list's lookups and the three ways a
// program goes in (merge, ignore, move the one in the way), the programs a game plugin
// offers (also from a mod's Root folder, also after a mod was renamed), the older
// "custom" lists, and what is read from and written to the settings. The game plugin is
// uibase's stand-in with a few answers steered. Build and run: run.ps1 in this folder.
#include "testkit.h"
#include "testlog.h"

#include "executableslist.h"
#include "test_fakes.h"

#include <QCoreApplication>

using namespace MOBase;

namespace
{
QString g_dir;

// the game plugin: the folder it lives in and the programs it offers
struct Game : uitest::FakeGame
{
  QDir dir;
  QList<ExecutableInfo> exes;
  QDir gameDirectory() const override { return dir; }
  QDir dataDirectory() const override { return QDir(dir.absoluteFilePath("Data")); }
  QList<ExecutableInfo> executables() const override { return exes; }
};

using Map = std::map<QString, QVariant>;

Map saved(const QString& title, const QString& binary, const QString& args = {},
          const QString& steam = {}, const QString& wd = {}, bool toolbar = false,
          bool ownIcon = false, bool hide = false)
{
  return {{"title", title},     {"binary", binary},       {"arguments", args},
          {"steamAppID", steam}, {"workingDirectory", wd}, {"toolbar", toolbar},
          {"ownicon", ownIcon},  {"hide", hide}};
}

QString path(const QString& relative)
{
  return g_dir + "/" + relative;
}

void executable()
{
  Executable blank;
  CHECK(blank.title().isEmpty());
  CHECK(blank.flags() == Executable::Flags());
  CHECK(!blank.isShownOnToolbar());
  CHECK(!blank.usesOwnIcon());
  CHECK(!blank.hide());

  Executable titled("Tool");
  CHECK(titled.title() == "Tool");
  titled.title("Renamed")
      .binaryInfo(QFileInfo("C:/a/b.exe"))
      .arguments("-x 1")
      .steamAppID("123")
      .workingDirectory("C:/a")
      .flags(Executable::Hide | Executable::UseApplicationIcon);
  CHECK(titled.title() == "Renamed");
  CHECK(titled.binaryInfo() == QFileInfo("C:/a/b.exe"));
  CHECK(titled.arguments() == "-x 1");
  CHECK(titled.steamAppID() == "123");
  CHECK(titled.workingDirectory() == "C:/a");
  CHECK(titled.hide());
  CHECK(titled.usesOwnIcon());
  CHECK(!titled.isShownOnToolbar());
  titled.setShownOnToolbar(true);
  CHECK(titled.isShownOnToolbar());
  CHECK(titled.hide());  // the others stay
  titled.setShownOnToolbar(false);
  CHECK(!titled.isShownOnToolbar());

  // from a plugin's program: options of one item stay together
  ExecutableInfo info("Plugin", QFileInfo("C:/game/p.exe"));
  info.withArgument("-HmdEnable 1").withArgument("-x").withSteamAppId("77").withWorkingDirectory(
      QDir("C:/game/work"));
  Executable fromPlugin(info, Executable::UseApplicationIcon);
  CHECK(fromPlugin.title() == "Plugin");
  CHECK(fromPlugin.arguments() == "-HmdEnable 1 -x");
  CHECK(fromPlugin.steamAppID() == "77");
  CHECK(fromPlugin.workingDirectory() == "C:/game/work");
  CHECK(fromPlugin.usesOwnIcon());

  Executable other("Other");
  other.arguments("-o").flags(Executable::ShowInToolbar);
  titled.mergeFrom(other);
  CHECK(titled.title() == "Other");
  CHECK(titled.arguments() == "-o");
  CHECK(titled.isShownOnToolbar());
  CHECK(!titled.hide());
}

void listBasics()
{
  ExecutablesList list;
  CHECK(list.empty());
  CHECK(list.size() == 0);
  CHECK(list.begin() == list.end());
  const ExecutablesList& clist = list;
  CHECK(clist.begin() == clist.end());

  list.setExecutable(Executable("One").arguments("a"));
  list.setExecutable(Executable("Two"));
  CHECK(list.size() == 2);
  CHECK(!list.empty());
  CHECK(clist.begin() != clist.end());
  CHECK(std::distance(clist.begin(), clist.end()) == 2);

  // a title is found whatever its case, unless that is asked for
  CHECK(list.find("one") != list.end());
  CHECK(list.find("one", true) == list.end());
  CHECK(clist.find("ONE") != clist.end());
  CHECK(clist.find("ONE", true) == clist.end());
  CHECK(list.titleExists("TWO"));
  CHECK(!list.titleExists("Three"));

  // setting one that is there merges it into the one that is, whatever the case
  list.setExecutable(Executable("ONE").arguments("b"));
  CHECK(list.size() == 2);
  CHECK(list.get("ONE").arguments() == "b");
  list.setExecutable(Executable("Brand new"));
  CHECK(list.size() == 3);
  list.setExecutable(Executable("Free"));
  list.setExecutable(Executable("Free 2"));
  CHECK(list.size() == 5);

  // a title that doesn't clash with the others
  CHECK(list.makeNonConflictingTitle("Fresh") == QString("Fresh"));
  CHECK(list.makeNonConflictingTitle("Two") == QString("Two (1)"));

  // lookups that fail
  bool threw = false;
  try {
    list.get("nope");
  } catch (const std::runtime_error& e) {
    threw = std::string(e.what()).find("executable not found: nope") != std::string::npos;
  }
  CHECK(threw);
  threw = false;
  try {
    clist.get("nope");
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);

  // two programs that don't exist aren't the same one (QFileInfo says they are)
  list.setExecutable(Executable("Gone").binaryInfo(QFileInfo(path("gone.exe"))));
  threw = false;
  try {
    list.getByBinary(QFileInfo(path("other-gone.exe")));
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);
  // the same missing one written another way is still found
  CHECK(list.getByBinary(QFileInfo(path("sub/../GONE.exe"))).title() == "Gone");
  list.remove("Gone");

  kit::write(path("bin.exe"));
  kit::write(path("other.exe"));
  list.setExecutable(Executable("Bin").binaryInfo(QFileInfo(path("bin.exe"))));
  CHECK(list.getByBinary(QFileInfo(path("bin.exe"))).title() == "Bin");
  CHECK(list.getByBinary(QFileInfo(path("./BIN.EXE"))).title() == "Bin");
  threw = false;
  try {
    list.getByBinary(QFileInfo(path("other.exe")));
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);

  list.remove("bin");
  CHECK(!list.titleExists("Bin"));
  list.remove("never there");
  CHECK(list.size() == 5);

  // titles run out: a hundred "T (n)" in the way
  ExecutablesList crowded;
  crowded.setExecutable(Executable("T"));
  for (int i = 1; i < 99; ++i) {
    crowded.setExecutable(Executable(QString("T (%1)").arg(i)));
  }
  CHECK(crowded.makeNonConflictingTitle("T") == QString("T (99)"));
  crowded.setExecutable(Executable("T (99)"));
  CHECK(!crowded.makeNonConflictingTitle("T"));
  CHECK(kit::logHas("ran out of executable titles"));
}

void saving(const QString& gameDir)
{
  // what is saved comes back
  ExecutablesList list;
  list.setExecutable(Executable("A")
                         .binaryInfo(QFileInfo("C:/a.exe"))
                         .arguments("-a")
                         .steamAppID("5")
                         .workingDirectory("C:/")
                         .flags(Executable::ShowInToolbar | Executable::Hide));
  list.setExecutable(Executable("B").flags(Executable::UseApplicationIcon |
                                           Executable::UseVfsWhenDeployed));
  const auto maps = list.toSaved();
  CHECK(maps.size() == 2);
  CHECK(maps[0].at("title") == "A");
  CHECK(maps[0].at("toolbar").toBool());
  CHECK(!maps[0].at("ownicon").toBool());
  CHECK(maps[0].at("hide").toBool());
  CHECK(maps[1].at("ownicon").toBool());
  // "usevfs" only where it is set
  CHECK(maps[0].count("usevfs") == 0);
  CHECK(maps[1].at("usevfs").toBool());

  Game game;
  game.dir = QDir(gameDir);
  ExecutablesList loaded;
  loaded.loadFrom(&game, maps, {}, {});
  CHECK(loaded.size() == 2);
  CHECK(loaded.get("A").isShownOnToolbar() && loaded.get("A").hide());
  CHECK(loaded.get("A").steamAppID() == "5");
  CHECK(loaded.get("B").usesOwnIcon());
  CHECK(loaded.get("B").flags().testFlag(Executable::UseVfsWhenDeployed));
  CHECK(!loaded.get("A").flags().testFlag(Executable::UseVfsWhenDeployed));
  CHECK(loaded.toSaved() == maps);

  // a list with keys missing reads them as empty
  ExecutablesList sparse;
  sparse.loadFrom(&game, {Map{{"title", "Only a title"}}}, {}, {});
  CHECK(sparse.size() == 1);
  CHECK(sparse.get("Only a title").arguments().isEmpty());
  CHECK(sparse.get("Only a title").flags() == Executable::Flags());
}

void pluginPrograms(const QString& gameDir)
{
  kit::write(gameDir + "/game.exe");
  kit::write(gameDir + "/loader.exe");
  Game game;
  game.dir = QDir(gameDir);
  game.exes.append(ExecutableInfo("Game", QFileInfo(gameDir + "/game.exe")));
  game.exes.append(ExecutableInfo("Loader", QFileInfo(gameDir + "/loader.exe")));
  game.exes.append(ExecutableInfo("Not installed", QFileInfo(gameDir + "/missing.exe")));

  ExecutablesList list;
  // only the ones that exist; the virtual folder explorer is there when it is shipped
  auto programs = list.getPluginExecutables(&game);
  CHECK(programs.size() == 2);
  CHECK(programs[0].usesOwnIcon());
  const QString explorer = QCoreApplication::applicationDirPath() + "/explorer++/Explorer++.exe";
  kit::write(explorer);
  programs = list.getPluginExecutables(&game);
  CHECK(programs.size() == 3);
  CHECK(programs.back().title() == "Explore Virtual Folder");
  CHECK(programs.back().arguments().contains("Data"));
  QFile::remove(explorer);
  QDir(QCoreApplication::applicationDirPath() + "/explorer++").rmdir(".");

  // adding what is missing: all of them, then nothing, then only what the user kept
  CHECK(list.addMissingFromPlugin(&game, {}, {}));
  CHECK(list.size() == 2);
  CHECK(!list.addMissingFromPlugin(&game, {}, {}));
  list.remove("Loader");
  CHECK(!list.addMissingFromPlugin(&game, {"loader"}, {}));  // removed by the user: stays so
  CHECK(!list.titleExists("Loader"));
  CHECK(list.addMissingFromPlugin(&game, {}, {}));
  CHECK(list.titleExists("Loader"));

  // reset: the ones in the way are renamed, the plugin's come back
  list.get("Game").arguments("user's");
  const auto renamed = list.resetFromPlugin(&game);
  CHECK(std::find(renamed.begin(), renamed.end(),
                  std::pair<QString, QString>("Game", "Game (1)")) != renamed.end());
  CHECK(list.get("Game").arguments().isEmpty());
  CHECK(list.get("Game (1)").arguments() == "user's");
  CHECK(kit::logHas("was in the way and was renamed to 'Game (1)'", true));

  // a hundred titles in the way: the plugin's program can't be put back
  ExecutablesList crowded;
  crowded.setExecutable(Executable("Game"));
  for (int i = 1; i < 100; ++i) {
    crowded.setExecutable(Executable(QString("Game (%1)").arg(i)));
  }
  const auto size = crowded.size();
  crowded.resetFromPlugin(&game);
  CHECK(kit::logHas("could not be renamed"));
  CHECK(crowded.size() == size + 1);  // Loader came back, Game didn't
}

void renamedPrograms(const QString& dir)
{
  const QString mods = dir + "/mods";
  const QString gameDir = dir + "/game2";
  kit::write(mods + "/NewName/bin/tool.exe");
  kit::write(gameDir + "/f4se_loader.exe");
  Game game;
  game.dir = QDir(gameDir);
  game.exes.append(ExecutableInfo("Tool", QFileInfo(mods + "/NewName/bin/tool.exe")));
  game.exes.append(ExecutableInfo("Loader", QFileInfo(gameDir + "/f4se_loader.exe")));
  game.exes.append(ExecutableInfo("Elsewhere", QFileInfo(dir + "/other/elsewhere.exe")));
  kit::write(dir + "/other/elsewhere.exe");
  game.exes.append(ExecutableInfo("Top", QFileInfo(mods + "/top.exe")));
  kit::write(mods + "/top.exe");

  ExecutablesList list;
  // saved before the mod was renamed and the loader's file renamed
  list.setExecutable(Executable("Tool").binaryInfo(QFileInfo(mods + "/OldName/bin/tool.exe")));
  list.setExecutable(Executable("Loader").binaryInfo(QFileInfo(gameDir + "/f4sevr_loader.exe")));
  // a path the user chose that is missing for now (another drive): stays
  list.setExecutable(Executable("Elsewhere").binaryInfo(QFileInfo("Z:/unplugged/elsewhere.exe")));
  // in the mods folder itself, with a different file name
  list.setExecutable(Executable("Top").binaryInfo(QFileInfo(mods + "/old-top.exe")));
  CHECK(list.addMissingFromPlugin(&game, {}, mods));
  CHECK(list.get("Tool").binaryInfo().absoluteFilePath() == QFileInfo(mods + "/NewName/bin/tool.exe").absoluteFilePath());
  CHECK(kit::logHas("updating the path of plugin executable 'Tool'"));
  CHECK(list.get("Loader").binaryInfo().absoluteFilePath() == QFileInfo(gameDir + "/f4se_loader.exe").absoluteFilePath());
  CHECK(list.get("Elsewhere").binaryInfo().filePath() == "Z:/unplugged/elsewhere.exe");
  // a file straight under the mods folder has no mod name to compare, but it is in the
  // same folder as the plugin's: it moves
  CHECK(list.get("Top").binaryInfo().absoluteFilePath() == QFileInfo(mods + "/top.exe").absoluteFilePath());

  // no mods folder: only the same-folder rule applies
  ExecutablesList noMods;
  noMods.setExecutable(Executable("Tool").binaryInfo(QFileInfo(mods + "/OldName/bin/tool.exe")));
  CHECK(!noMods.addMissingFromPlugin(&game, {"loader", "elsewhere", "top"}, {}));
  // a path outside the mods folder, whatever the name
  ExecutablesList outside;
  outside.setExecutable(Executable("Tool").binaryInfo(QFileInfo(dir + "/other/OldName/bin/tool.exe")));
  CHECK(!outside.addMissingFromPlugin(&game, {"loader", "elsewhere", "top"}, mods));
}

void rootPrograms(const QString& dir)
{
  const QString mods    = dir + "/rootmods";
  const QString gameDir = dir + "/game3";
  kit::write(mods + "/ModA/Root/skse64_loader.exe");
  kit::write(mods + "/ModB/Root/only_b.exe");
  kit::write(mods + "/ModC/Root/only_b.exe");   // two mods with the same file
  kit::write(mods + "/ModOff/Root/only_off.exe");
  kit::write(mods + "/ModD/Root/Data/in_data.exe");
  QDir().mkpath(gameDir);

  Game game;
  game.dir = QDir(gameDir);
  ExecutableInfo script("Script extender", QFileInfo(gameDir + "/skse64_loader.exe"));
  script.withArgument("-a").withArgument("-b").withSteamAppId("489830");
  game.exes.append(script);
  game.exes.append(ExecutableInfo("Both", QFileInfo(gameDir + "/only_b.exe")));
  game.exes.append(ExecutableInfo("Off", QFileInfo(gameDir + "/only_off.exe")));
  game.exes.append(ExecutableInfo("Outside", QFileInfo(dir + "/elsewhere/outside.exe")));
  game.exes.append(ExecutableInfo("Nameless", QFileInfo(gameDir + "/")));
  game.exes.append(ExecutableInfo("Data", QFileInfo(gameDir + "/Data/in_data.exe")));

  ExecutablesList list;
  // without a filter no mod's Root counts
  CHECK(!list.addFromModRoots(&game, {}, mods));
  list.setRootModFilter([](const QString& mod) {
    return mod != "ModOff";
  });
  CHECK(!list.addFromModRoots(&game, {}, {}));  // no mods folder
  CHECK(list.addFromModRoots(&game, {}, mods));
  CHECK(list.size() == 2);
  const auto& se = list.get("Script extender");
  CHECK(se.binaryInfo().absoluteFilePath() == QFileInfo(mods + "/ModA/Root/skse64_loader.exe").absoluteFilePath());
  CHECK(se.arguments() == "-a -b");
  CHECK(se.steamAppID() == "489830");
  CHECK(se.workingDirectory() == QDir(gameDir).absolutePath());
  CHECK(list.get("Data").binaryInfo().absoluteFilePath().contains("ModD"));
  CHECK(!list.titleExists("Both"));   // two mods have it: no telling which
  CHECK(!list.titleExists("Off"));    // the mod that has it is off
  CHECK(!list.titleExists("Outside"));
  // already in the list, or removed by the user: not added again
  CHECK(!list.addFromModRoots(&game, {}, mods));
  list.remove("Data");
  CHECK(!list.addFromModRoots(&game, {"DATA"}, mods));

  // the same through the plugin's programs, which asks for it first
  ExecutablesList viaMissing;
  viaMissing.setRootModFilter([](const QString&) {
    return true;
  });
  CHECK(viaMissing.addMissingFromPlugin(&game, {}, mods));
  CHECK(viaMissing.titleExists("Script extender"));
}

void upgrading(const QString& dir)
{
  const QString gameDir = dir + "/game4";
  kit::write(gameDir + "/plugin_tool.exe");
  Game game;
  game.dir = QDir(gameDir);
  ExecutableInfo info("Plugin tool", QFileInfo(gameDir + "/plugin_tool.exe"));
  info.withWorkingDirectory(QDir(gameDir));
  game.exes.append(info);

  // a 2.2.0 list: "custom" is a key it still has; the plugin's programs were never
  // saved with their binary or working directory
  ExecutablesList list;
  Map old = saved("Plugin tool", gameDir + "/gone.exe");
  old["custom"] = false;
  Map custom = saved("Mine", gameDir + "/mine.exe", "-m", {}, "C:/mine");
  custom["custom"] = true;
  list.loadFrom(&game, {old, custom, saved("Plugin tool 2", {}), saved("Elsewhere", {})}, {}, {});
  CHECK(list.get("Plugin tool").binaryInfo().absoluteFilePath() ==
        QFileInfo(gameDir + "/plugin_tool.exe").absoluteFilePath());
  CHECK(list.get("Plugin tool").workingDirectory() == QDir(gameDir).path());
  // one that had both already keeps them
  ExecutablesList keeps;
  Map complete = saved("Plugin tool", gameDir + "/plugin_tool.exe", {}, {}, "C:/custom");
  complete["custom"] = true;
  keeps.loadFrom(&game, {complete}, {}, {});
  CHECK(keeps.get("Plugin tool").workingDirectory() == "C:/custom");
  // a plugin program that isn't in the list is left to the plugin
  ExecutablesList other;
  Map unrelated = saved("Unrelated", {});
  unrelated["custom"] = true;
  other.loadFrom(&game, {unrelated}, {}, {});
  CHECK(other.titleExists("Plugin tool"));  // added as a new one by loadFrom itself

  // an older list whose plugin program the user removed: nothing to upgrade it from
  ExecutablesList gone;
  Map oldGone = saved("Mine", gameDir + "/mine.exe");
  oldGone["custom"] = true;
  gone.loadFrom(&game, {oldGone}, {"Plugin tool"}, {});
  CHECK(!gone.titleExists("Plugin tool"));
  CHECK(gone.titleExists("Mine"));

  // loading adds the plugin's programs except the ones the user removed or renamed
  ExecutablesList removed;
  removed.loadFrom(&game, {}, {"PLUGIN TOOL"}, {});
  CHECK(!removed.titleExists("Plugin tool"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  kit::captureLog("executableslist_test");
  g_dir = kit::scratch("executableslist");

  executable();
  listBasics();
  saving(path("game0"));
  pluginPrograms(path("game1"));
  renamedPrograms(g_dir);
  rootPrograms(g_dir);
  upgrading(g_dir);

  return kit::finish("executableslist_test");
}

// MO2 Revamped: tests for what a game plugin declares for a real deployment
// (deploymentapi.cpp): reading the answer, the plugins without the method, the
// programs it marks, the plan built from the mods in their order, and that
// plan put on disk by the engine and given back. Only on folders made below
// the folder given on the command line.
#include "deploymentapi.h"
#include "deployengine.h"
#include "rootcopy.h"

#include "deploymentapi_plugin.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <cstdio>

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
    std::fflush(stdout);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QString g_root;

void put(const QString& path, const QByteArray& bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) {
    std::printf("can't write %s\n", qUtf8Printable(path));
  }
}

QByteArray get(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

QVariantMap target(const QString& id, const QString& path)
{
  return {{"id", id}, {"path", path}};
}

const Deploy::Item* item(const Deploy::Target& t, const QString& rel)
{
  for (const auto& i : t.files) {
    if (i.relativePath.compare(rel, Qt::CaseInsensitive) == 0) {
      return &i;
    }
  }
  return nullptr;
}

void testParse()
{
  using DeploymentApi::parse;

  // a plugin without the method, or one that answers nothing
  CHECK(!parse(QVariant()).valid() && parse(QVariant()).problems.isEmpty());

  // not a map, no executables, no targets
  CHECK(!parse(QVariant(QStringLiteral("x"))).problems.isEmpty());
  CHECK(!parse(QVariantMap{{"targets", QVariantList{target("mods", "C:/A/Mods")}}}).valid());
  CHECK(!parse(QVariantMap{{"executables", "bin/bg3.exe"}}).valid());

  // a full one; a single string counts as a list
  QVariantMap mods = target("mods", "C:\\Docs\\BG3\\Mods");
  mods["from"]     = QVariantList{"Mods", "PAK_FILES"};
  mods["include"]  = "*.pak";
  mods["rules"]    = QVariantList{QVariantMap{{"pattern", "*.log"}, {"action", "leave"}},
                                  QVariantMap{{"pattern", "*.tmp"}, {"action", "collect"}},
                                  QVariantMap{{"pattern", "*"}}};
  QVariantMap bin  = target("bin", "C:/Game/bin");
  bin["technique"] = "copy";
  bin["from"]      = "bin";
  bin["capture"]   = "-";
  QVariantMap one  = target("settings", "C:/Docs/BG3/PlayerProfiles/Public");
  one["technique"] = "Link";
  one["files"] =
      QVariantList{QVariantMap{{"path", "modsettings.lsx"}, {"source", "C:/I/profiles/a/m.lsx"}}};
  const auto d = parse(QVariantMap{{"executables", QVariantList{"bin/bg3.exe", "bin/bg3_dx11.exe"}},
                                   {"targets", QVariantList{mods, bin, one}}});
  CHECK(d.valid());
  CHECK(d.executables.size() == 2 && d.targets.size() == 3);
  CHECK(d.targets[0].target.path == "C:/Docs/BG3/Mods");
  CHECK(d.targets[0].target.technique == Deploy::Technique::Junction);
  CHECK(d.targets[0].from == QStringList({"Mods", "PAK_FILES"}));
  CHECK(d.targets[0].include == QStringList({"*.pak"}));
  CHECK(d.targets[0].target.rules.size() == 3 &&
        d.targets[0].target.rules[0].action == Deploy::NewFile::Leave &&
        d.targets[0].target.rules[1].action == Deploy::NewFile::Collect &&
        d.targets[0].target.rules[2].action == Deploy::NewFile::Capture);
  CHECK(d.targets[1].target.technique == Deploy::Technique::Copy && d.targets[1].capture == "-");
  CHECK(d.targets[2].target.technique == Deploy::Technique::Link &&
        d.targets[2].target.files.size() == 1);
  // the lock by default next to the first target
  CHECK(d.lockFile == "C:/Docs/BG3/mo2r-deploy.lock");
  CHECK(parse(QVariantMap{{"executables", "a.exe"},
                          {"lock", "D:/x.lock"},
                          {"targets", QVariantList{mods}}})
            .lockFile == "D:/x.lock");

  // what makes a declaration unusable
  auto bad = [&](const QVariantMap& t) {
    return !parse(QVariantMap{{"executables", "a.exe"}, {"targets", QVariantList{t}}}).valid();
  };
  CHECK(bad(target("a b", "C:/x")));
  CHECK(bad(target("", "C:/x")));
  CHECK(bad(target("mods", "relative/x")));
  QVariantMap t = target("mods", "C:/x");
  t["technique"] = "symlink";
  CHECK(bad(t));
  t              = target("mods", "C:/x");
  // the mod's own folder is a folder inside the mod
  t["from"]      = ".";
  CHECK(!bad(t));
  CHECK(parse(QVariantMap{{"executables", "a.exe"}, {"targets", QVariantList{t}}})
            .targets[0]
            .from == QStringList({QString()}));
  t["from"]      = "../outside";
  CHECK(bad(t));
  t["from"]      = "C:/elsewhere";
  CHECK(bad(t));
  t              = target("mods", "C:/x");
  t["files"]     = QVariantList{QVariantMap{{"path", "../a"}, {"source", "C:/m/a"}}};
  CHECK(bad(t));
  t["files"]     = QVariantList{QVariantMap{{"path", "a"}, {"source", "relative"}}};
  CHECK(bad(t));
  t              = target("mods", "C:/x");
  t["rules"]     = QVariantList{QVariantMap{{"pattern", "*"}, {"action", "delete"}}};
  CHECK(bad(t));
  t["rules"]     = QVariantList{QVariantMap{{"action", "leave"}}};
  CHECK(bad(t));
  t              = target("mods", "C:/x");
  t["capture"]   = "../up";
  CHECK(bad(t));
  // a junction straight to a folder: no files, a full path, a junction
  t              = target("saves", "C:/x");
  t["to"]        = "C:/I/profiles/a/saves";
  CHECK(!bad(t));
  CHECK(parse(QVariantMap{{"executables", "a.exe"}, {"targets", QVariantList{t}}})
            .targets[0]
            .target.linkTo == "C:/I/profiles/a/saves");
  t["to"]        = "relative";
  CHECK(bad(t));
  t["to"]        = "C:/I/profiles/a/saves";
  t["technique"] = "copy";
  CHECK(bad(t));
  t["technique"] = "junction";
  t["from"]      = "saves";
  CHECK(bad(t));
  CHECK(!parse(QVariantMap{{"executables", "a.exe"},
                           {"targets", QVariantList{target("m", "C:/x"), target("M", "C:/y")}}})
              .valid());
  CHECK(!parse(QVariantMap{{"executables", "a.exe"},
                           {"lock", "relative.lock"},
                           {"targets", QVariantList{target("m", "C:/x")}}})
              .valid());
}

void testQuery()
{
  // a plugin written before the method: nothing, and no warning
  PlainGame plain;
  CHECK(!DeploymentApi::query(&plain, "C:/p").isValid());
  CHECK(!DeploymentApi::query(nullptr, "C:/p").isValid());
  OddGame odd;
  CHECK(!DeploymentApi::query(&odd, "C:/p").isValid());
  CHECK(!DeploymentApi::supported(&odd));

  DeclaringGame game;
  game.answer = QVariantMap{{"executables", "bin/bg3.exe"},
                            {"targets", QVariantList{target("mods", "C:/x")}}};
  const QVariant a = DeploymentApi::query(&game, "C:/I/profiles/Default");
  CHECK(game.asked == "C:/I/profiles/Default");
  CHECK(DeploymentApi::parse(a).valid());

  // whether the game supports it at all: asked without a profile
  game.answer = QVariantMap{{"executables", QStringList{"bin/bg3.exe"}}};
  CHECK(DeploymentApi::supported(&game));
  CHECK(game.asked.isEmpty());
  // the Python bridge has the method for every game: no answer, not supported
  game.answer = QVariant();
  CHECK(!DeploymentApi::supported(&game));
  CHECK(!DeploymentApi::supported(&plain));
  CHECK(!DeploymentApi::supported(nullptr));

  // on unless the plugin says otherwise (Cyberpunk 2077's is new)
  CHECK(DeploymentApi::onByDefault(&game) && DeploymentApi::onByDefault(&plain) &&
        DeploymentApi::onByDefault(nullptr));
  game.answer = QVariantMap{{"executables", QStringList{"bin/bg3.exe"}}};
  CHECK(DeploymentApi::onByDefault(&game));
  game.answer = QVariantMap{{"executables", QStringList{"a.exe"}}, {"default", false}};
  CHECK(!DeploymentApi::onByDefault(&game) && DeploymentApi::supported(&game));
  CHECK(game.asked.isEmpty());
}

void testMarks()
{
  DeploymentApi::Declaration d;
  d.executables = {"bin/bg3.exe", "bin\\bg3_dx11.exe", "D:/Tools/Launcher/LariLauncher.exe"};
  const QString game = "C:/Games/Baldurs Gate 3";
  CHECK(DeploymentApi::marks(d, "C:\\Games\\Baldurs Gate 3\\bin\\BG3.exe", game));
  CHECK(DeploymentApi::marks(d, game + "/bin/bg3_dx11.exe", game));
  CHECK(DeploymentApi::marks(d, "d:/tools/launcher/lariLauncher.exe", game));
  CHECK(!DeploymentApi::marks(d, game + "/bg3.exe", game));
  CHECK(!DeploymentApi::marks(d, "C:/Tools/bg3mm/BG3ModManager.exe", game));
  CHECK(DeploymentApi::executablePaths(d, game).first() ==
        "c:/games/baldurs gate 3/bin/bg3.exe");

  // the programs the plugin keeps on the VFS
  d = DeploymentApi::parse(QVariantMap{{"executables", "bin/x64/Cyberpunk2077.exe"},
                                       {"vfs", "tools/redmod/bin/redMod.exe"},
                                       {"targets", QVariantList{target("bin", "C:/G/bin")}}});
  CHECK(d.valid() && d.vfs.size() == 1);
  CHECK(DeploymentApi::keepsVfs(d, "C:\\G\\tools\\redmod\\bin\\REDmod.exe", "C:/G"));
  CHECK(!DeploymentApi::keepsVfs(d, "C:/G/bin/x64/Cyberpunk2077.exe", "C:/G"));
  CHECK(!DeploymentApi::marks(d, "C:/G/tools/redmod/bin/redMod.exe", "C:/G"));
}

// Cyberpunk's layout: files that are only read linked inside a folder of
// copies, a hidden file left out, a copy the game wrote taken to Overwrite
void testLinkedFiles()
{
  const QString base = g_root + "/linked";
  QDir(base).removeRecursively();
  const QString mods = base + "/mods", ow = base + "/overwrite", game = base + "/game";
  put(mods + "/CET/bin/x64/version.dll", "loader");
  put(mods + "/CET/r6/audioware/song.OGG", "a long song");
  put(mods + "/CET/r6/scripts/a.reds", "script");
  put(mods + "/CET/r6/scripts/b.reds.mohidden", "hidden");
  put(mods + "/Radio/root/r6/scripts/a.reds", "a later script");
  put(ow + "/r6/cache/final.redscripts", "compiled before");
  put(game + "/r6/cache/final.redscripts", "the game's");
  put(game + "/bin/x64/game.exe", "game");

  QVariantMap r6  = target("r6", game + "/r6");
  r6["technique"] = "copy";
  r6["from"]      = QVariantList{"r6", "root/r6"};
  r6["link"]      = QVariantList{"*.archive", "*.ogg"};
  QVariantMap bin = target("bin", game + "/bin");
  bin["technique"] = "copy";
  bin["from"]      = QVariantList{"bin", "root/bin"};
  const auto d     = DeploymentApi::parse(QVariantMap{{"executables", "bin/x64/game.exe"},
                                                      {"lock", base + "/docs/x.lock"},
                                                      {"targets", QVariantList{bin, r6}}});
  CHECK(d.valid());
  const auto p =
      DeploymentApi::plan(d, {mods + "/CET", mods + "/Radio", ow}, mods, ow, {}, "test");
  const auto& t = p.targets[1];
  CHECK(t.files.size() == 3 && item(t, "scripts/b.reds.mohidden") == nullptr);
  CHECK(item(t, "audioware/song.OGG") && item(t, "audioware/song.OGG")->link);
  CHECK(item(t, "scripts/a.reds") && !item(t, "scripts/a.reds")->link);

  const QString state = base + "/deploy";
  const auto r        = Deploy::deploy(p, state);
  CHECK(r.ok && r.linked == 1 && r.copied == 3 && r.copiedForLinks == 0);
  CHECK(get(game + "/r6/scripts/a.reds") == "a later script");
  CHECK(get(game + "/r6/cache/final.redscripts") == "compiled before");
  CHECK(get(game + "/bin/x64/version.dll") == "loader");
  // the game runs: it compiles, keeps a setting, and leaves the mod alone
  put(game + "/r6/cache/final.redscripts", "compiled again, longer");
  put(game + "/bin/x64/mods/settings.json", "new");
  put(game + "/r6/scripts/a.reds", "changed in the game folder");
  const auto back = Deploy::restore(state);
  CHECK(back.ok && back.conflicts.isEmpty() && back.modified.isEmpty());
  CHECK(get(game + "/r6/cache/final.redscripts") == "the game's");
  CHECK(get(ow + "/r6/cache/final.redscripts") == "compiled again, longer");
  CHECK(get(ow + "/bin/x64/mods/settings.json") == "new");
  CHECK(get(ow + "/r6/scripts/a.reds") == "changed in the game folder");
  CHECK(get(mods + "/Radio/root/r6/scripts/a.reds") == "a later script");
  CHECK(get(mods + "/CET/r6/audioware/song.OGG") == "a long song");
  CHECK(!QFileInfo::exists(game + "/r6/audioware") && !QFileInfo::exists(game + "/r6/scripts") &&
        !QFileInfo::exists(game + "/bin/x64/version.dll") &&
        !QFileInfo::exists(game + "/bin/x64/mods"));
  CHECK(get(game + "/bin/x64/game.exe") == "game");
}

// two mods and Overwrite, the later one's file over the earlier one's, the
// explicit file over all of them; then on disk and back
void testPlanAndDeploy()
{
  const QString base = g_root + "/plan";
  QDir(base).removeRecursively();
  const QString mods = base + "/mods", ow = base + "/overwrite", prof = base + "/profiles/A";
  put(mods + "/First/Mods/a.pak", "first a");
  put(mods + "/First/Mods/b.pak", "first b");
  put(mods + "/First/Mods/readme.txt", "not a pak");
  put(mods + "/Second/PAK_FILES/A.pak", "second a");
  put(mods + "/Second/Mods/sub/c.pak", "second c");
  put(mods + "/Second/bin/NativeMods/x.dll", "x");
  put(ow + "/Mods/b.pak", "overwrite b");
  put(prof + "/modsettings.lsx", "profile order");
  const QString docs = base + "/docs", gameBin = base + "/game/bin";
  put(docs + "/Mods/user.pak", "the user's");
  put(docs + "/Public/modsettings.lsx", "the user's order");
  put(gameBin + "/bg3.exe", "game");

  QVariantMap m = target("mods", docs + "/Mods");
  m["from"]     = QVariantList{"Mods", "PAK_FILES"};
  m["include"]  = "*.pak";
  QVariantMap b = target("bin", gameBin);
  b["technique"] = "copy";
  b["from"]      = "bin";
  QVariantMap s  = target("settings", docs + "/Public");
  s["technique"] = "copy";
  s["files"] = QVariantList{QVariantMap{{"path", "modsettings.lsx"}, {"source", prof + "/modsettings.lsx"}}};
  s["capture"] = "-";
  const auto d = DeploymentApi::parse(QVariantMap{
      {"executables", "bin/bg3.exe"}, {"targets", QVariantList{m, b, s}}});
  CHECK(d.valid());

  const QStringList folders = {mods + "/First", mods + "/Second", ow};
  const auto p = DeploymentApi::plan(d, folders, mods, ow, prof, "test instance");
  CHECK(p.owner == "test instance" && p.lockFile == docs + "/mo2r-deploy.lock");
  CHECK(p.sourceRoots.size() == 3 && p.sourceRoots.contains(prof));
  CHECK(p.targets.size() == 3);
  const auto& tm = p.targets[0];
  CHECK(tm.files.size() == 3);
  CHECK(item(tm, "a.pak") && item(tm, "a.pak")->source == mods + "/Second/PAK_FILES/A.pak");
  CHECK(item(tm, "b.pak") && item(tm, "b.pak")->source == ow + "/Mods/b.pak");
  CHECK(item(tm, "sub/c.pak") != nullptr);
  CHECK(item(tm, "readme.txt") == nullptr);
  CHECK(tm.captureDir == ow + "/Mods");
  CHECK(p.targets[1].files.size() == 1 && item(p.targets[1], "NativeMods/x.dll"));
  CHECK(p.targets[1].captureDir == ow + "/bin");
  CHECK(p.targets[2].files.size() == 1 && p.targets[2].captureDir.isEmpty());

  const QString state = base + "/instance/deploy/bg3";
  const auto r = Deploy::deploy(p, state);
  CHECK(r.ok);
  CHECK(get(docs + "/Mods/a.pak") == "second a");
  CHECK(get(docs + "/Mods/b.pak") == "overwrite b");
  CHECK(get(docs + "/Mods/sub/c.pak") == "second c");
  CHECK(!QFileInfo::exists(docs + "/Mods/user.pak"));
  CHECK(get(gameBin + "/NativeMods/x.dll") == "x");
  CHECK(get(docs + "/Public/modsettings.lsx") == "profile order");
  CHECK(Deploy::hasJournal(state));

  const auto back = Deploy::restore(state);
  CHECK(back.ok);
  CHECK(get(docs + "/Mods/user.pak") == "the user's");
  CHECK(!QFileInfo::exists(docs + "/Mods/a.pak"));
  CHECK(!QFileInfo::exists(gameBin + "/NativeMods/x.dll"));
  CHECK(get(docs + "/Public/modsettings.lsx") == "the user's order");
  CHECK(get(gameBin + "/bg3.exe") == "game");
  CHECK(!Deploy::hasJournal(state));
}

// --leave <instance> <target folder>: a deployment made for the instance and
// left in place, as a crash would, for MO2's --restore-deploy to give back
int leaveDeployed(const QString& instance, const QString& folder)
{
  const QString mods = instance + "/mods", ow = instance + "/overwrite";
  put(mods + "/A/Mods/mod.pak", "the mod's");
  QDir().mkpath(ow);
  QVariantMap m = target("mods", folder + "/Mods");
  m["from"]     = "Mods";
  const auto d  = DeploymentApi::parse(
      QVariantMap{{"executables", "bin/game.exe"}, {"targets", QVariantList{m}}});
  const auto r = Deploy::deploy(DeploymentApi::plan(d, {mods + "/A", ow}, mods, ow, {}, instance),
                                instance + "/deploy/Game");
  std::printf("deployed: %s %s\n", r.ok ? "yes" : "no", qUtf8Printable(r.error));
  return r.ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv)
{
  if (argc == 4 && QString::fromLocal8Bit(argv[1]) == "--leave") {
    return leaveDeployed(QDir::cleanPath(QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[2]))),
                         QDir::cleanPath(QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[3]))));
  }
  if (argc < 2) {
    std::printf("usage: deploymentapi_test <work folder>\n");
    return 2;
  }
  g_root = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1])));
  QDir().mkpath(g_root);
  g_root = QFileInfo(g_root).absoluteFilePath();
  RootCopy::setLogger([](bool, const QString&) {});

  testParse();
  testQuery();
  testMarks();
  testPlanAndDeploy();
  testLinkedFiles();

  std::printf("deploymentapi_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}

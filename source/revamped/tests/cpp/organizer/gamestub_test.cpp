// MO2 Revamped: tests for gamestub.cpp (not shipped): what plugin-games.json keeps of a game
// plugin, the stand-in made from it without the DLL, and the real DLL (the fixtures'
// game_plugin.dll, a fake game plugin) loaded the first time something only it knows is
// asked, with the path and variant the stand-in was given. No organizer, no window.
// Build and run: coverage.ps1 -Only organizer -OnlyTests gamestub_test
#include "gamestub.h"
#include "plugincontainer_plugins.h"

#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QBuffer>
#include <QJsonArray>
#include <QLocale>
#include <QPixmap>

using namespace MOBase;

namespace
{
QString g_dll;

// a loaded game plugin with everything describe() records
class Described : public ptest::Game
{
public:
  bool icon = true;
  QList<PluginSetting> list;

  QString localizedName() const override { return "Local " + c.name; }
  QString description() const override { return "about it"; }
  VersionInfo version() const override { return VersionInfo(1, 2, 3); }
  QList<PluginSetting> settings() const override { return list; }
  QString displayGameName() const override { return "Display " + c.name; }
  QString lootGameName() const override { return "loot"; }
  QStringList validShortNames() const override { return {"a", "b"}; }
  QString gameNexusName() const override { return "nexus"; }
  int nexusModOrganizerID() const override { return 12; }
  int nexusGameID() const override { return 34; }
  QString steamAPPId() const override { return "489830"; }
  QString binaryName() const override { return "game.exe"; }
  QString getLauncherName() const override { return "launcher.exe"; }
  QString getSupportURL() const override { return "https://example.invalid"; }
  QIcon gameIcon() const override
  {
    if (!icon) {
      return {};
    }
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::red);
    return QIcon(pixmap);
  }
};

// asks everything only the real plugin knows; whether all of it came back empty
bool allDefaults(const GameStub& s)
{
  s.initializeProfile(QDir("x"), IPluginGame::CONFIGURATION);
  return s.listSaves(QDir("x")).empty() && !s.isInstalled() && s.gameIcon().isNull() &&
         s.gameDirectory() == QDir() && s.dataDirectory() == QDir() &&
         s.secondaryDataDirectories().isEmpty() && s.documentsDirectory() == QDir() &&
         s.savesDirectory() == QDir() && s.executables().isEmpty() &&
         s.executableForcedLoads().isEmpty() && s.primaryPlugins().isEmpty() &&
         s.enabledPlugins().isEmpty() && s.primarySources().isEmpty() &&
         s.iniFiles().isEmpty() && s.DLCPlugins().isEmpty() && s.CCPlugins().isEmpty() &&
         !s.looksValid(QDir("x")) && s.gameVersion().isEmpty();
}

void testDescribe()
{
  CHECK(GameStub::describe(nullptr).isEmpty());
  Described game;
  game.c.name   = "My Game";
  game.c.master = "other";
  CHECK(GameStub::describe(&game).isEmpty());
  game.c.master.clear();  // (a game can't have requirements: IPluginGame's is final)

  game.variants = {"GOG", "Steam"};
  game.list     = {PluginSetting("count", "how many", 5),
                   PluginSetting("on", "whether", true),
                   PluginSetting("path", "where", QString("c:/x")),
                   PluginSetting("big", "a long one", QVariant::fromValue<qlonglong>(7)),
                   PluginSetting("none", "nothing", QVariant())};
  const QJsonObject o = GameStub::describe(&game);
  CHECK(o["name"] == "My Game");
  CHECK(o["localizedName"] == "Local My Game");
  CHECK(o["language"] == QLocale().name());
  CHECK(!o["icon"].toString().isEmpty());
  CHECK(o["settings"].toArray().size() == 5);

  // the stand-in says what was recorded, without loading anything
  GameStub stub(o, "z:/there/is/no.dll");
  CHECK(stub.loadedReal() == nullptr);
  CHECK(stub.metadata() == o);
  CHECK(stub.name() == "My Game");
  CHECK(stub.localizedName() == "Local My Game");
  CHECK(stub.author() == "test");
  CHECK(stub.description() == "about it");
  CHECK(stub.version() == VersionInfo(1, 2, 3));
  CHECK(stub.gameName() == "My Game");
  CHECK(stub.displayGameName() == "Display My Game");
  CHECK(stub.gameShortName() == "My Game");
  CHECK(stub.lootGameName() == "loot");
  CHECK(stub.validShortNames() == QStringList{"a", "b"});
  CHECK(stub.gameNexusName() == "nexus");
  CHECK(stub.nexusModOrganizerID() == 12);
  CHECK(stub.nexusGameID() == 34);
  CHECK(stub.steamAPPId() == "489830");
  CHECK(stub.binaryName() == "game.exe");
  CHECK(stub.getLauncherName() == "launcher.exe");
  CHECK(stub.getSupportURL() == "https://example.invalid");
  CHECK(stub.gameVariants() == QStringList{"GOG", "Steam"});
  const auto settings = stub.settings();
  CHECK(settings.size() == 5);
  if (settings.size() == 5) {
    // each default keeps its type
    CHECK(settings[0].key == "count" && settings[0].description == "how many");
    CHECK(settings[0].defaultValue.metaType().id() == QMetaType::Int &&
          settings[0].defaultValue.toInt() == 5);
    CHECK(settings[1].defaultValue.metaType().id() == QMetaType::Bool);
    CHECK(settings[2].defaultValue == QVariant("c:/x"));
    CHECK(settings[3].defaultValue.metaType().id() == QMetaType::LongLong);
    CHECK(!settings[4].defaultValue.isValid() || settings[4].defaultValue.isNull());
  }
  // the icon as the real plugin drew it
  const QIcon icon = stub.gameIcon();
  CHECK(!icon.isNull() &&
        icon.pixmap(32, 32).toImage().pixelColor(5, 5) == QColor(Qt::red));
  CHECK(stub.loadedReal() == nullptr);
  CHECK(!kit::logHas("could not be loaded"));

  game.icon = false;
  CHECK(!GameStub::describe(&game).contains("icon"));
}

// a game as describe() would have recorded the fixture's, in another language or this one
QJsonObject recorded(const QString& name, bool sameLanguage = true)
{
  return {{"name", name},
          {"gameName", name},
          {"localizedName", "recorded " + name},
          {"description", "recorded"},
          {"language", sameLanguage ? QLocale().name() : QString("xx_XX")}};
}

void testUnloadable()
{
  kit::logLines().clear();
  GameStub stub(recorded("DllGame", false), "z:/there/is/no.dll");
  CHECK(stub.init(nullptr));
  // recorded in another language, and the real one can't be had: what was recorded
  CHECK(stub.localizedName() == "recorded DllGame");
  CHECK(kit::logHas("could not be loaded"));
  CHECK(stub.description() == "recorded");
  CHECK(allDefaults(stub));
  CHECK(stub.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None);
  CHECK(stub.sortMechanism() == IPluginGame::SortMechanism::NONE);
  CHECK(!kit::logHas("could not be loaded"));  // tried once
  stub.detectGame();
  stub.setGamePath("c:/x");
  stub.setGameVariant("v");
  CHECK(stub.loadedReal() == nullptr);

  // the DLL holds another game (unloaded with the stand-in: the next one makes anew)
  {
    GameStub other(recorded("Another"), g_dll);
    CHECK(!other.isInstalled());
    CHECK(kit::logHas("another game"));
  }

  // the real plugin refuses to initialize
  qputenv("MO2R_DLL_GAME_INIT_FAIL", "1");
  {
    GameStub failing(recorded("DllGame"), g_dll);
    ptest::Organizer organizer;
    CHECK(failing.init(&organizer));
    CHECK(!failing.isInstalled());
    CHECK(kit::logHas("failed to initialize"));
    CHECK(failing.loadedReal() == nullptr);
  }
  qunsetenv("MO2R_DLL_GAME_INIT_FAIL");
}

void testLoaded()
{
  kit::logLines().clear();
  ptest::Organizer organizer;
  {
    GameStub stub(recorded("DllGame"), g_dll);
    stub.init(&organizer);
    stub.setGamePath("c:/games/mine");
    stub.setGameVariant("GOG");
    CHECK(stub.loadedReal() == nullptr);
    // the first question only the real plugin answers loads it
    CHECK(!stub.isInstalled());
    CHECK(stub.loadedReal() != nullptr);
    CHECK(kit::logHas("loaded the game plugin"));
    auto* real = dynamic_cast<ptest::Game*>(stub.loadedReal());
    IPluginGame* loaded = stub.loadedReal();
    CHECK(loaded->gameName() == "DllGame");
    CHECK(stub.localizedName() == "recorded DllGame");
    // asked through, the fixture's answers (all empty)
    CHECK(allDefaults(stub));
    CHECK(stub.loadOrderMechanism() == loaded->loadOrderMechanism());
    CHECK(stub.sortMechanism() == loaded->sortMechanism());
    stub.detectGame();
    stub.setGamePath("c:/games/other");
    stub.setGameVariant("Steam");
    CHECK(real == nullptr || real->detected >= 1);
  }

  // another language: the real plugin says its name and description
  {
    GameStub stub(recorded("DllGame", false), g_dll);
    const QString localized = stub.localizedName();
    CHECK(stub.loadedReal() != nullptr &&
          localized == stub.loadedReal()->localizedName());
    CHECK(stub.description() == "a fake plugin");
    CHECK(stub.gameIcon().isNull());
  }

  // a recorded icon that isn't a picture: the real plugin's
  {
    QJsonObject game = recorded("DllGame");
    game["icon"]     = "bm90IGEgcG5n";
    GameStub stub(game, g_dll);
    CHECK(stub.gameIcon().isNull());
    CHECK(stub.loadedReal() != nullptr);
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("gamestub_test");
  g_dll = QString::fromLocal8Bit(argv[argc - 1]) + "/qtplugins/game_plugin.dll";
  CHECK(QFile::exists(g_dll));

  testDescribe();
  testUnloadable();
  testLoaded();

  return kit::finish("gamestub_test");
}

// MO2 Revamped: tests for plugincontainer.cpp (not shipped): the plugins of every kind the container
// knows, registered from the static plugins of this program and from a fake proxy's files (with
// several interfaces under one name), what the container asks of its host (the organizer each plugin
// is given, the plugin settings and blacklist, whether a plugin is enabled and what turning one off
// takes with it), the requirements, the plugins/ folder (files that can't be loaded, a blacklist,
// the "plugin failed last time" question, plugin-games.json written, read and used to leave out
// the plugins of other games or to stand in for a game's DLL), loading, unloading and reloading, the
// problems the container reports as a diagnosis, and a container with no host (the windows that open
// before an instance is). The plugins, the organizer and the host are fakes (plugincontainer_plugins.h)
// and the program's folder is a folder in the temp folder (PluginContainer::setApplicationDirectory).
// Build and run: coverage.ps1 -Only organizer -OnlyTests plugincontainer_test
#include "plugincontainer.h"

#include "../fault_seam.h"

#include "gamestub.h"
#include "instancemanager.h"
#include "iuserinterface.h"
#include "plugincontainer_plugins.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsutilities.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QPluginLoader>
#include <QStandardPaths>
#include <QtPlugin>

#include <array>
#include <memory>
#include <stdexcept>

using namespace MOBase;
using namespace ptest;

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
QString g_root;
QString g_app;
QString g_dlls;  // the Qt plugin DLLs coverage.ps1 built

bool has(const std::string& text)
{
  return kit::logHas(text, false);
}

QString clean(const QString& p)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(p));
}

// ---- the static plugins: slots the tests fill

std::array<QObject*, 16> g_slots{};

template <size_t N>
QObject* slotInstance()
{
  return g_slots[N];
}

// metadata that says nothing: Qt reads every static plugin's while looking for its own (the
// first window's accessibility plugins, for one)
QPluginMetaData noMetaData()
{
  // the header (format 1, the Qt it was built with, no processor features) and an empty CBOR map
  static const unsigned char data[] = {1, QT_VERSION_MAJOR, QT_VERSION_MINOR, 0, 0xbf, 0xff};
  return QPluginMetaData{data, sizeof(data)};
}

template <size_t... N>
void registerSlots(std::index_sequence<N...>)
{
  (qRegisterStaticPluginFunction(QStaticPlugin{&slotInstance<N>, &noMetaData}), ...);
}

void useStatic(std::initializer_list<QObject*> list)
{
  g_slots.fill(nullptr);
  size_t i = 0;
  for (QObject* o : list) {
    g_slots[i++] = o;
  }
}

// ---- a user interface

class Ui : public IUserInterface
{
public:
  QMainWindow window;
  void registerModPage(IPluginModPage*) override {}
  void installTranslator(const QString&) override {}
  bool closeWindow() override { return true; }
  void setWindowEnabled(bool) override {}
  void displayModInformation(ModInfoPtr, unsigned int, ModInfoTabIDs) override {}
  void updateBSAList(const QStringList&, const QStringList&) override {}
  DelayedFileWriterBase& archivesWriter() override { throw std::logic_error("not used"); }
  QMainWindow* mainWindow() override { return &window; }
};

// ---- helpers

// counts a signal of the container that carries a plugin
struct Count
{
  int n = 0;
  Count(PluginContainer& pc, void (PluginContainer::*signal)(IPlugin*))
  {
    QObject::connect(&pc, signal, &pc, [this](IPlugin*) {
      ++n;
    });
  }
  int count() const { return n; }
};

struct Env
{
  Host* host = nullptr;
  std::unique_ptr<PluginContainer> pc;
};

Env hosted()
{
  Env e;
  auto h  = std::make_unique<Host>();
  e.host  = h.get();
  e.pc    = std::make_unique<PluginContainer>(std::move(h));
  return e;
}

template <class T>
T* make(const QString& name)
{
  auto* p   = new T;
  p->c.name = name;
  return p;
}

IPlugin* asPlugin(QObject* o)
{
  return qobject_cast<IPlugin*>(o);
}

QString pluginsDir()
{
  return g_app + "/plugins";
}

// a file of the plugins folder, as the path a proxy lists
QString pf(const QString& name)
{
  return pluginsDir() + "/" + name;
}

void resetFolders()
{
  QDir(pluginsDir()).removeRecursively();
  QDir().mkpath(pluginsDir());
  QFile::remove(g_app + "/MO2-Revamped-Global.ini");
  QDir(g_root + "/data").removeRecursively();
  qApp->setProperty("revampedInstanceGame", QVariant());
  qApp->setProperty("dataPath", QVariant());
  g_slots.fill(nullptr);
}

// ---- no host: the windows that open before an instance is

void noHost()
{
  std::printf("-- no host\n");
  resetFolders();

  auto* plain   = make<Plain>("Plain");
  auto* tool    = make<Tool>("Tool");
  auto* inst    = make<Installer>("Installer");
  auto* page    = make<ModPage>("Page");
  auto* prev    = make<Preview>("Preview");
  auto* proxy   = make<Proxy>("Proxy");
  auto* diag    = make<DiagnosePlugin>("Diag");
  auto* game    = make<Game>("Fallout 4");
  auto* dup     = make<Plain>("Plain");  // the name is taken
  auto* notOne  = new QObject;          // not a plugin

  // the proxy's files: a game and a diagnosis of one name (the game is the better interface), the
  // same the other way round, an object that is not a plugin, nothing, a file nobody made
  proxy->files = {"a.py", "b.py", "c.py", "d.py"};
  QObject* dualGame = nullptr;
  QObject* dualDiag = nullptr;
  proxy->makers["a.py"] = [&] {
    dualGame = make<Game>("Dual");
    dualDiag = make<DiagnosePlugin>("Dual");
    return QList<QObject*>{dualGame, dualDiag};
  };
  QObject* otherDiag = nullptr;
  QObject* otherGame = nullptr;
  proxy->makers["b.py"] = [&] {
    otherDiag = make<DiagnosePlugin>("Other");
    otherGame = make<Game>("Other");
    return QList<QObject*>{otherDiag, otherGame};
  };
  QObject* stray = new QObject;
  proxy->makers["c.py"] = [&] {
    return QList<QObject*>{stray, nullptr};
  };

  useStatic({plain, tool, inst, page, prev, proxy, diag, game, dup, notOne, nullptr});
  {
    PluginContainer pc{std::unique_ptr<IPluginHost>()};
    Count registered(pc, &PluginContainer::pluginRegistered);
    pc.loadPlugins();

    CHECK(pc.plugins<IPluginTool>().size() == 1 && pc.plugins<IPluginTool>()[0] == tool);
    CHECK(pc.plugins<IPluginInstaller>().size() == 1);
    CHECK(pc.plugins<IPluginModPage>().size() == 1);
    CHECK(pc.plugins<IPluginPreview>().size() == 1);
    CHECK(pc.plugins<IPluginProxy>().size() == 1);
    CHECK(pc.plugins<IPluginGame>().size() == 3);  // Fallout 4, Dual, Other
    CHECK(game->detected == 1);
    CHECK(pc.plugins<IPluginFileMapper>().size() == 3);  // Diag, Dual, Other (the diagnoses)
    // the container itself is the last diagnosis
    CHECK(pc.plugins<IPluginDiagnose>().back() == &pc);
    CHECK(registered.count() > 8);

    // by name, by diagnosis, by mapper, by game
    CHECK(pc.plugin("Tool") == static_cast<IPlugin*>(tool));
    CHECK(pc.plugin("Nobody") == nullptr);
    CHECK(pc.plugin(static_cast<IPluginDiagnose*>(diag)) == static_cast<IPlugin*>(diag));
    CHECK(pc.plugin(static_cast<IPluginDiagnose*>(&pc)) == nullptr);
    CHECK(pc.game("Fallout 4") == game && pc.game("Starfield") == nullptr);
    CHECK(pc.managedGame() == nullptr);

    // plugins with no host are not initialized, except the proxy (with no organizer)
    CHECK(plain->c.inits == 0 && dup->c.inits == 0 && tool->c.inits == 0 && game->c.inits == 0);
    CHECK(proxy->c.inits == 1 && proxy->c.given == nullptr);
    CHECK(has("Trying to register two plugins with the name 'Plain'"));
    CHECK(has("called with a non IPlugin QObject"));

    // the interfaces of each
    CHECK(pc.implementedInterfaces(asPlugin(tool)) == QStringList{"Tool"});
    // either of the two "Plain" got there first
    IPlugin* kept = pc.plugin("Plain");
    QObject* lost = kept == asPlugin(plain) ? static_cast<QObject*>(dup) : static_cast<QObject*>(plain);
    CHECK(kept != nullptr && pc.implementedInterfaces(kept) == QStringList{"Plugin"});
    CHECK(pc.implementedInterfaces(asPlugin(diag)) == QStringList({"Diagnose", "File Mapper"}));
    CHECK(pc.topImplementedInterface(asPlugin(tool)) == "Tool");
    CHECK(pc.topImplementedInterface(asPlugin(diag)) == "Diagnose");
    CHECK(pc.implementedInterfaces(static_cast<IPlugin*>(nullptr)).isEmpty());
    CHECK(pc.topImplementedInterface(asPlugin(lost)).isEmpty());  // never registered
    CHECK(PluginContainer::pluginInterfaces().size() == 9);
    CHECK(PluginContainer::pluginInterfaces().front() == "Game");

    // the proxied plugins: two interfaces under one name are one plugin and its hidden child
    CHECK(dualGame && dualDiag && otherGame && otherDiag);
    auto* dg = asPlugin(dualGame);
    auto* dd = asPlugin(dualDiag);
    CHECK(pc.plugin("Dual") == dg);
    CHECK(pc.requirements(dd).master() == dg);
    CHECK(pc.requirements(dg).children().empty());   // the same name: a hidden master isn't a child
    CHECK(pc.requirements(dg).proxy() == static_cast<IPluginProxy*>(proxy));
    CHECK(pc.requirements(static_cast<IPlugin*>(proxy)).proxied().size() >= 4);
    CHECK(pc.requirements(dg).proxied().empty());
    // the other order: the better interface takes the name
    CHECK(pc.plugin("Other") == asPlugin(otherGame));
    CHECK(has("replacing plugin 'Other'"));
    CHECK(has("failed to load. If this plugin is for an older version of MO"));
    CHECK(pc.pluginFileNames().contains("a.py"));  // the proxy's own list
    CHECK(pc.pluginFileNames().size() == 4);

    // the diagnosis the container is
    CHECK(pc.activeProblems().empty());
    CHECK(pc.hasGuidedFix(1) == false);
    pc.startGuidedFix(1);
    CHECK(pc.shortDescription(42) == "Description missing");
    CHECK(pc.fullDescription(42) == "Description missing");
    CHECK(pc.gameFeatures().featuresKnown() == false);

    // loading again starts from nothing
    useStatic({});
    pc.loadPlugins();
    CHECK(pc.plugins<IPluginTool>().empty() && pc.plugin("Tool") == nullptr);
    delete lost;
  }
  delete notOne;
  delete stray;
}

// ---- with a host

struct World
{
  Host* host = nullptr;
  std::unique_ptr<PluginContainer> pc;
  Game *skyrim = nullptr, *fallout = nullptr;
  Plain *p = nullptr, *q = nullptr, *r = nullptr, *s = nullptr, *t = nullptr, *broken = nullptr;
  Tool* tool           = nullptr;
  Installer* installer = nullptr;
  ModPage* page        = nullptr;
  Preview* preview     = nullptr;
  DiagnosePlugin* diag = nullptr;
  Proxy* proxy         = nullptr;
  std::shared_ptr<Requirement> unmet;
  Plain* needy = nullptr;
};

World world()
{
  resetFolders();
  World w;
  w.skyrim  = make<Game>("Skyrim Special Edition");
  w.fallout = make<Game>("Fallout 4");
  w.p       = make<Plain>("P");
  w.q       = make<Plain>("Q");
  w.q->c.enabledByDefault = false;
  w.r       = make<Plain>("R");
  w.s       = make<Plain>("S");
  w.t       = make<Plain>("T");
  w.t->c.master = "P";
  w.r->c.requirements = {PluginRequirementFactory::pluginDependency(QStringList{"S"})};
  w.s->c.requirements = {PluginRequirementFactory::pluginDependency(QStringList{"R"})};  // a cycle
  w.broken  = make<Plain>("Broken");
  w.broken->c.initOk = false;
  w.needy   = make<Plain>("Needy");
  w.unmet   = std::make_shared<Requirement>(false);
  w.needy->c.requirements = {w.unmet};
  w.tool      = make<Tool>("Tool");
  w.installer = make<Installer>("Installer");
  w.page      = make<ModPage>("Page");
  w.preview   = make<Preview>("Preview");
  w.diag      = make<DiagnosePlugin>("Diag");
  w.proxy     = make<Proxy>("Proxy");
  useStatic({w.skyrim, w.fallout, w.p, w.q, w.r, w.s, w.t, w.broken, w.needy, w.tool,
             w.installer, w.page, w.preview, w.diag, w.proxy});
  auto h  = std::make_unique<Host>();
  w.host  = h.get();
  w.host->game      = w.fallout;
  w.host->diagnosis = make<DiagnosePlugin>("Program");
  w.pc    = std::make_unique<PluginContainer>(std::move(h));
  return w;
}

void registering()
{
  std::printf("-- with a host\n");
  World w = world();
  w.pc->loadPlugins();
  auto& pc  = *w.pc;
  auto& host = *w.host;

  // each plugin was given its own organizer, as a child of its object; the one that failed was
  // not registered
  CHECK(w.p->c.inits == 1 && w.p->c.given != nullptr);
  CHECK(w.p->c.given->parent() == w.p);
  CHECK(w.skyrim->c.inits == 1 && w.skyrim->detected == 1);
  CHECK(w.broken->c.inits >= 1);
  CHECK(has("plugin failed to initialize"));
  CHECK(host.created >= 14);
  CHECK(host.registered.size() >= 13);
  CHECK(host.managers == 1);  // the installer
  CHECK(host.connected == 1);
  CHECK(pc.plugins<IPluginDiagnose>().size() >= 3);  // Diag, the container and the program's
  CHECK(pc.plugins<IPluginDiagnose>()[pc.plugins<IPluginDiagnose>().size() - 2] == &pc);
  CHECK(pc.plugins<IPluginDiagnose>().back() == static_cast<IPluginDiagnose*>(host.diagnosis));
  CHECK(pc.managedGame() == w.fallout);
  CHECK(pc.previewGenerator().previewSupported("txt", false));
  CHECK(!pc.previewGenerator().previewSupported("png", false));
  CHECK(pc.pluginFileNames().isEmpty());

  // enabled: the managed game only; the plugin's own default or what is saved; a master's say;
  // what the plugin needs
  CHECK(pc.isEnabled(static_cast<IPlugin*>(w.fallout)));
  CHECK(!pc.isEnabled(static_cast<IPlugin*>(w.skyrim)));
  CHECK(pc.isEnabled(static_cast<IPlugin*>(w.p)));
  CHECK(!pc.isEnabled(static_cast<IPlugin*>(w.q)));
  host.values["Q/enabled"] = true;
  CHECK(pc.isEnabled("Q"));
  host.values["P/enabled"] = false;
  CHECK(!pc.isEnabled("P"));
  CHECK(!pc.isEnabled("T"));  // follows its master
  host.values["P/enabled"] = true;
  CHECK(pc.isEnabled("T"));
  CHECK(!pc.isEnabled("Needy"));
  CHECK(!pc.isEnabled("Nobody"));
  w.unmet->met = true;
  CHECK(pc.isEnabled("Needy"));
  w.unmet->met = false;
  CHECK(pc.isEnabled(static_cast<IPluginDiagnose*>(w.diag)));
  CHECK(!pc.isEnabled(static_cast<IPluginDiagnose*>(&pc)));

  // what a plugin says about itself
  const auto& rp = pc.requirements(static_cast<IPlugin*>(w.p));
  CHECK(!rp.isCorePlugin() && rp.canEnable() && rp.problems().empty());
  CHECK(pc.requirements(static_cast<IPlugin*>(w.fallout)).isCorePlugin());
  CHECK(pc.requirements(static_cast<IPlugin*>(w.needy)).problems().size() == 1);
  CHECK(!pc.requirements(static_cast<IPlugin*>(w.needy)).canEnable());
  CHECK(rp.master() == nullptr && rp.proxy() == nullptr);
  CHECK(rp.children() == std::vector<IPlugin*>{static_cast<IPlugin*>(w.t)});
  CHECK(pc.requirements(static_cast<IPlugin*>(w.t)).master() == static_cast<IPlugin*>(w.p));
  CHECK(pc.requirements(static_cast<IPlugin*>(w.proxy)).proxied().empty());
  CHECK(pc.requirements(static_cast<IPlugin*>(w.r)).requiredFor().size() >= 1);

  // turning plugins off: what needs them goes first, then their children; on again
  Count off(pc, &PluginContainer::pluginDisabled);
  Count on(pc, &PluginContainer::pluginEnabled);
  pc.setEnabled(static_cast<IPlugin*>(w.s), false);
  CHECK(host.values["S/enabled"] == QVariant(false));
  CHECK(host.values["R/enabled"] == QVariant(false));  // R needed S
  pc.setEnabled(static_cast<IPlugin*>(w.p), false);
  CHECK(host.values["P/enabled"] == QVariant(false) && host.values["T/enabled"] == QVariant(false));
  CHECK(off.count() >= 4);
  pc.setEnabled(static_cast<IPlugin*>(w.p), true, false);
  CHECK(host.values["P/enabled"] == QVariant(true) && host.values["T/enabled"] == QVariant(true));
  pc.setEnabled(static_cast<IPlugin*>(w.s), false, false);
  CHECK(on.count() == 2);

  // a diagnosis tells the container its problems changed
  int diagnosisUpdates = 0;
  QObject::connect(&pc, &PluginContainer::diagnosisUpdate, &pc, [&] {
    ++diagnosisUpdates;
  });
  w.diag->changed();
  CHECK(diagnosisUpdates == 1);
  CHECK(!pc.implementInterface<IPluginGame>(static_cast<IPlugin*>(host.diagnosis)));

  // starting the plugins: each gets the window and its organizer is started
  Ui ui;
  const int started = host.started;
  pc.startPlugins(&ui);
  CHECK(host.started - started >= 13);
  CHECK(host.lastWindow == &ui.window);
  CHECK(w.tool->c.parentWidget == &ui.window && w.installer->c.parentWidget == &ui.window);
  CHECK(w.page->c.parentWidget == &ui.window);

  // unloading a plugin that no loader made: it goes, with an error in the log; the managed game stays
  w.tool->setProperty("filepath", "static-tool.dll");
  Count gone(pc, &PluginContainer::pluginUnregistered);
  const int stopped = host.stopped;
  pc.unloadPlugin("static-tool.dll");
  CHECK(gone.count() == 1 && pc.plugin("Tool") == nullptr);
  CHECK(has("loader for plugin Tool does not exist"));
  CHECK(host.stopped == stopped + 1 && !host.unregistered.empty());
  // a diagnosis and file mapper goes from both lists
  w.diag->setProperty("filepath", "static-diag.dll");
  pc.unloadPlugin("static-diag.dll");
  CHECK(pc.plugin("Diag") == nullptr);
  bool refused = false;
  try {
    pc.unloadPlugin("");
  } catch (const std::exception& e) {
    refused = std::string(e.what()).find("currently managed game") != std::string::npos;
  }
  CHECK(refused);
  QCoreApplication::processEvents();
  kit::logLines().clear();
}

// ---- the container with a proxy at work

void proxying()
{
  std::printf("-- proxied plugins\n");
  World w = world();
  // what the proxy makes from its files
  Tool* fileTool   = nullptr;
  Game* fileGame   = nullptr;
  w.proxy->files   = {"first.py", "second.py", "broken.py"};
  w.proxy->makers["first.py"] = [&] {
    fileTool        = make<Tool>("FileTool");
    fileGame        = make<Game>("FileGame");
    return QList<QObject*>{fileTool, fileGame};
  };
  w.proxy->makers["second.py"] = [&] {
    auto* a = make<Tool>("Second");
    return QList<QObject*>{a};
  };
  w.proxy->makers["broken.py"] = [&] {
    auto* a   = make<Tool>("BrokenTool");
    a->c.initOk = false;
    return QList<QObject*>{a};
  };
  w.pc->loadPlugins();
  auto& pc = *w.pc;
  CHECK(pc.plugin("FileTool") != nullptr && pc.plugin("Second") != nullptr);
    CHECK(has("loaded plugin 'FileTool' from 'first.py'"));
  CHECK(pc.requirements(asPlugin(fileTool)).proxy() == static_cast<IPluginProxy*>(w.proxy));
  CHECK(pc.requirements(static_cast<IPlugin*>(w.proxy)).proxied().size() >= 3);
  CHECK(pc.pluginFileNames().size() == 3);

  // the proxy's files are loaded, unloaded and reloaded by name
  Count registered(pc, &PluginContainer::pluginRegistered);
  pc.unloadPlugin("first.py");
  CHECK(w.proxy->unloaded == QStringList({"first.py", "first.py"}));  // each of its two plugins
  CHECK(pc.plugin("FileTool") == nullptr);
  CHECK(pc.game("FileGame") == nullptr);
  CHECK(w.host->unregistered.size() >= 2);
  pc.loadPlugin("first.py");
  CHECK(pc.plugin("FileTool") != nullptr);
  CHECK(registered.count() >= 2);
  pc.reloadPlugin("first.py");
  CHECK(pc.plugin("FileTool") != nullptr);
  // a name nobody has, a file no proxy lists, a folder that is not a plugin
  pc.loadPlugin("nobody.py");
  QDir().mkpath(pluginsDir() + "/not-a-plugin");
  pc.loadPlugin(pluginsDir() + "/not-a-plugin");
  pc.unloadPlugin("nobody.py");
  QCoreApplication::processEvents();
  kit::logLines().clear();
}

// a real Qt plugin DLL in the plugins folder: loaded by file and by folder, unloaded, and what
// plugin-games.json keeps of a game plugin
void realDlls()
{
  std::printf("-- real plugin DLLs\n");
  World w = world();
  CHECK(QFile::copy(g_dlls + "/tool_plugin.dll", pf("tool_plugin.dll")));
  QDir().mkpath(pf("gamefolder"));
  kit::write(pf("gamefolder/readme.txt"), "not a library");
  CHECK(QFile::copy(g_dlls + "/game_plugin.dll", pf("gamefolder/game_plugin.dll")));
  w.pc->loadPlugins();
  auto& pc = *w.pc;
  CHECK(pc.plugin("DllTool") != nullptr && pc.game("DllGame") != nullptr);
  CHECK(has("loaded plugin 'DllTool' from 'tool_plugin.dll'"));
  CHECK(pc.pluginFileNames().size() == 2);
  const QJsonObject files = QJsonDocument::fromJson(kit::read(pf("plugin-games.json")))
                                .object()
                                .value("files")
                                .toObject();
  CHECK(files.value("game_plugin.dll").toObject().value("game").toObject().value("gameName") ==
        "DllGame");
  CHECK(!files.value("tool_plugin.dll").toObject().contains("game"));

  // unload by the DLL's path, load it again by file and by folder
  pc.unloadPlugin(clean(pf("tool_plugin.dll")));
  QCoreApplication::processEvents();
  CHECK(pc.plugin("DllTool") == nullptr);
  pc.loadPlugin(pf("tool_plugin.dll"));
  CHECK(pc.plugin("DllTool") != nullptr);
  pc.unloadPlugin(clean(pf("gamefolder/game_plugin.dll")));
  QCoreApplication::processEvents();
  CHECK(pc.game("DllGame") == nullptr);
  pc.loadPlugin(pf("gamefolder"));
  CHECK(pc.game("DllGame") != nullptr);
  // a second DLL of a plugin already there is refused
  QDir().mkpath(pf("again"));
  CHECK(QFile::copy(g_dlls + "/tool_plugin.dll", pf("again/tool_plugin2.dll")));
  pc.loadPlugin(pf("again/tool_plugin2.dll"));
  CHECK(has("failed to load (may be outdated)"));
  // a game plugin a stand-in couldn't take the place of: nothing is kept of it
  qputenv("MO2R_DLL_GAME_NAME", "DllGame2");
  qputenv("MO2R_DLL_GAME_MASTER", "DllTool");
  CHECK(QFile::copy(g_dlls + "/game_plugin.dll", pf("game2.dll")));
  w.pc->loadPlugins();
  qunsetenv("MO2R_DLL_GAME_NAME");
  qunsetenv("MO2R_DLL_GAME_MASTER");
  const QJsonObject again = QJsonDocument::fromJson(kit::read(pf("plugin-games.json")))
                                .object()
                                .value("files")
                                .toObject();
  CHECK(again.contains("game2.dll") && !again.value("game2.dll").toObject().contains("game"));

  // the instance selector's container (no organizer, so no game plugin's init() runs) keeps
  // what an earlier start found of the game plugin
  w.pc.reset();
  QCoreApplication::processEvents();
  useStatic({});
  // the second copies would take the names (a loaded DLL can be renamed, not deleted)
  CHECK(QFile::rename(pf("game2.dll"), pf("game2.dll.off")));
  CHECK(QFile::rename(pf("again/tool_plugin2.dll"), pf("again/tool_plugin2.off")));
  {
    PluginContainer selector{std::unique_ptr<IPluginHost>()};
    selector.loadPlugins();
  }
  const QJsonObject kept = QJsonDocument::fromJson(kit::read(pf("plugin-games.json")))
                               .object()
                               .value("files")
                               .toObject();
  CHECK(kept.value("game_plugin.dll").toObject().value("game").toObject().value("gameName") ==
        "DllGame");
  CHECK(!kept.contains("game2.dll"));
  kit::logLines().clear();
}

// Exercise the real plugin scan, checksum selection, Qt loader and registration.
// Windows may keep a DLL mapped after unload, so give each case its own tree.
void fomodRecovery()
{
  resetFolders();
  const QByteArray good = kit::read(g_dlls + "/fomod_plugin.dll");
  const QByteArray tool = kit::read(g_dlls + "/tool_plugin.dll");
  CHECK(!good.isEmpty() && !tool.isEmpty());
  const auto digest = [](const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
  };
  const auto sha = digest(good);
  enum class Result { Primary, Recovery, Rejected, Blocked, Absent };
  const auto run = [&](const QString& name, const QByteArray& installed,
                       const QByteArray& backup, const QByteArray& receipt, Result result) {
    std::printf("-- FOMOD recovery: %s\n", qPrintable(name));
    const QString root = g_root + "/fomod-" + name;
    const QString dll = "installer_fomod.dll";
    const QString primary = root + "/plugins/" + dll;
    const QString recovery = root + "/revamped-fomod/" + dll;
    CHECK(QDir().mkpath(root + "/plugins") && QDir().mkpath(root + "/data"));
    if (!installed.isNull())
      kit::write(primary, installed);
    kit::write(recovery, backup);
    kit::write(root + "/revamped-fomod/sha256.txt", receipt);
    CHECK(kit::read(root + "/revamped-fomod/sha256.txt") == receipt);

    PluginContainer::setApplicationDirectory(root);
    qApp->setProperty("dataPath", root + "/data");
    Env e = hosted();
    if (result == Result::Blocked)
      e.host->blacklisted << dll;
    kit::logLines().clear();
    e.pc->loadPlugins();
    const auto files = e.pc->pluginFileNames();
    if (result == Result::Primary || result == Result::Recovery) {
      const auto expected = result == Result::Primary ? primary : recovery;
      CHECK(files.size() == 1 && QFileInfo(files.front()) == QFileInfo(expected));
      CHECK(e.pc->plugin("DllFomod") != nullptr && e.host->managers == 1);
      CHECK(e.pc->activeProblems().empty());
      CHECK(has("using verified copy") == (result == Result::Recovery));
      // Even the recovery DLL must be registered under the original logical path.
      e.pc->unloadPlugin(clean(primary));
      CHECK(e.pc->plugin("DllFomod") == nullptr && e.pc->pluginFileNames().isEmpty());
    } else {
      CHECK(files.isEmpty() && e.pc->plugin("DllFomod") == nullptr);
      CHECK(e.host->managers == 0);
      if (result == Result::Rejected) {
        CHECK(e.pc->activeProblems() == std::vector<unsigned int>{1});
        CHECK(e.pc->fullDescription(1).contains(dll) && has("no verified copy"));
      } else {
        CHECK(e.pc->activeProblems().empty() && !has("FOMOD checksum"));
        CHECK(has("plugin \"installer_fomod.dll\" blacklisted") == (result == Result::Blocked));
      }
    }
    CHECK(QFileInfo::exists(primary) == !installed.isNull());
    CHECK(kit::read(primary) == installed && kit::read(recovery) == backup);
  };

  run("primary", good, good, sha, Result::Primary);
  run("damaged", "damaged", good, sha, Result::Recovery);
  run("both-damaged", "damaged", "bad backup", sha, Result::Rejected);
  run("wrong-iid", "damaged", tool, digest(tool), Result::Rejected);
  run("blocked", "damaged", good, sha, Result::Blocked);
  // RC.4 directs users to Update when the main DLL is missing.
  run("absent", {}, good, sha, Result::Absent);

  PluginContainer::setApplicationDirectory(g_app);
  qApp->setProperty("dataPath", QVariant());
  kit::logLines().clear();
}

// ---- the plugins/ folder

void folder()
{
  std::printf("-- plugins folder\n");
  World w = world();
  // files that can't be plugins: a library that is not one (its folder, too), other files
  kit::write(pluginsDir() + "/broken.dll", "this is not a library");
  kit::write(pluginsDir() + "/inside/inner.dll", "neither is this");
  kit::write(pluginsDir() + "/inside/a.txt", "x");
  kit::write(pluginsDir() + "/notes.txt", "x");
  kit::write(pluginsDir() + "/blocked.dll", "x");
  w.host->blacklisted << "blocked.dll";
  w.pc->loadPlugins();
  auto& pc = *w.pc;
  CHECK(has("failed to load plugin"));
  CHECK(has("plugin \"blocked.dll\" blacklisted"));
  CHECK(pc.activeProblems() == std::vector<unsigned int>{1});
  CHECK(pc.shortDescription(1) == "Some plugins could not be loaded");
  CHECK(pc.fullDescription(1).contains("broken.dll") && pc.fullDescription(1).startsWith("The following plugins"));
  // loading them one by one
  pc.loadPlugin(pluginsDir() + "/broken.dll");
  pc.loadPlugin(pluginsDir() + "/inside");
  CHECK(has("failed to load plugin"));
  kit::logLines().clear();
}

// "Mod Organizer failed to load the plugin last time": skip it, blacklist it, load it anyway, or
// close the question
void loadCheck()
{
  std::printf("-- load check\n");
  for (const QString answer : {QStringLiteral("Skip this plugin"), QStringLiteral("Blacklist this plugin"),
                               QStringLiteral("Load this plugin"), QStringLiteral("no such button")}) {
    World w = world();
    kit::write(pluginsDir() + "/first.dll", "x");
    kit::write(pluginsDir() + "/crashed.dll", "x");
    qApp->setProperty("dataPath", g_root + "/data");
    kit::write(g_root + "/data/plugin_loadcheck.tmp", "first.dll\ncrashed.dll\n");
    {
      kit::ButtonClicker clicker;
      clicker.answers = {answer};
      w.pc->loadPlugins();
      CHECK(clicker.closed == 1);
    }
    CHECK(has("loadcheck file found for plugin 'crashed.dll'"));
    if (answer.startsWith("Skip") || answer.startsWith("no such")) {
      CHECK(has("skipped for this session"));
      CHECK(has("user skipped plugin 'crashed.dll'"));
      CHECK(kit::read(g_root + "/data/plugin_loadcheck.tmp").contains("crashed.dll"));
    } else if (answer.startsWith("Blacklist")) {
      CHECK(w.host->blacklisted == QStringList{"crashed.dll"});
      CHECK(has("plugin \"crashed.dll\" blacklisted"));
      CHECK(!QFileInfo::exists(g_root + "/data/plugin_loadcheck.tmp"));
    } else {
      CHECK(has("user wants to load plugin 'crashed.dll' anyway"));
      CHECK(!QFileInfo::exists(g_root + "/data/plugin_loadcheck.tmp"));
    }
    kit::logLines().clear();
  }
  // A case-only rename must not retry the plugin (or its recovery copy).
  {
    World w = world();
    kit::write(pf("INSTALLER_FOMOD.DLL"), "broken");
    qApp->setProperty("dataPath", g_root + "/data");
    kit::write(g_root + "/data/plugin_loadcheck.tmp", "installer_fomod.dll\n");
    kit::ButtonClicker clicker;
    clicker.answers = {"Skip this plugin"};
    w.pc->loadPlugins();
    CHECK(clicker.closed == 1);
    CHECK(has("plugin \"INSTALLER_FOMOD.DLL\" skipped for this session"));
    CHECK(!has("FOMOD checksum"));
    kit::logLines().clear();
  }
  // a check file that opens and can't be read (another program holds part of it): no
  // hang, and no question about a part of it
  {
    World w = world();
    qApp->setProperty("dataPath", g_root + "/data");
    kit::write(g_root + "/data/plugin_loadcheck.tmp", "first.dll\ncrashed.dll\n");
    kit::ButtonClicker clicker;
    {
      faultseam::HangGuard guard("a load check file that can't be read", 60000);
      faultseam::LockedBytes held(
          QDir::toNativeSeparators(g_root + "/data/plugin_loadcheck.tmp").toStdWString());
      CHECK(held.locked());
      w.pc->loadPlugins();
    }
    CHECK(clicker.closed == 0);
    CHECK(has("can't be read"));
    QFile::remove(g_root + "/data/plugin_loadcheck.tmp");
    kit::logLines().clear();
  }
  // no check file left: nothing is asked
  World w = world();
  qApp->setProperty("dataPath", g_root + "/data");
  QDir().mkpath(g_root + "/data");
  w.pc->loadPlugins();
  CHECK(!QFileInfo::exists(g_root + "/data/plugin_loadcheck.tmp"));
  kit::logLines().clear();
}

// a proxy whose file throws while it is loaded: the user is told, the others load
void throwingFile()
{
  std::printf("-- a file that throws\n");
  World w = world();
  w.proxy->files = {"throws.py", "good.py"};
  w.proxy->makers["throws.py"] = []() -> QList<QObject*> {
    throw std::runtime_error("the file is not python");
  };
  w.proxy->makers["good.py"] = [] {
    return QList<QObject*>{make<Tool>("Good")};
  };
  kit::DialogCloser closer;
  w.pc->loadPlugins();
  CHECK(closer.closed == 1);
  CHECK(!closer.texts.empty() && closer.texts[0].contains("the file is not python"));
  CHECK(w.pc->plugin("Good") != nullptr);
  kit::logLines().clear();
}

// plugin-games.json: what each file serves, kept and used to leave out other games' plugins
void pluginGames()
{
  std::printf("-- plugin-games.json\n");
  QJsonObject files;
  {
    World w = world();
    // a proxied file of a tool for one game, one for every game, a game plugin, a master and its
    // child, and a proxy
    w.proxy->files = {pf("skyrim_tool.py"), pf("every.py"), pf("pair.py"), pf("gamefile.py"),
                      pf("package"), pf("other.py"), pf("subproxy.py")};
    w.proxy->makers[pf("subproxy.py")] = [&] {
      return QList<QObject*>{make<Proxy>("SubProxy")};
    };
    kit::write(pf("subproxy.py"), "subproxy");
    w.proxy->makers[pf("package")] = [&] {
      return QList<QObject*>{make<Tool>("Packaged")};
    };
    w.proxy->makers[pf("other.py")] = [&] {
      auto* t = make<Tool>("OtherRequirement");
      t->c.requirements = {std::make_shared<Requirement>(true)};
      return QList<QObject*>{t};
    };
    kit::write(pf("package/__init__.py"), "package");
    kit::write(pf("other.py"), "other");
    w.proxy->makers[pf("skyrim_tool.py")] = [&] {
      auto* t = make<Tool>("SkyrimTool");
      t->c.requirements = {PluginRequirementFactory::gameDependency(QStringList{"Skyrim Special Edition"})};
      return QList<QObject*>{t};
    };
    w.proxy->makers[pf("every.py")] = [&] {
      return QList<QObject*>{make<Tool>("EveryTool")};
    };
    w.proxy->makers[pf("pair.py")] = [&] {
      auto* a = make<Tool>("Pair");
      auto* b = make<DiagnosePlugin>("Pair");
      a->c.requirements = {PluginRequirementFactory::gameDependency(QStringList{"Fallout 4", "Skyrim Special Edition"})};
      return QList<QObject*>{a, b};
    };
    w.proxy->makers[pf("gamefile.py")] = [&] {
      return QList<QObject*>{make<Game>("ProxiedGame")};
    };
    for (const QString& f : {"skyrim_tool.py", "every.py", "pair.py", "gamefile.py"}) {
      kit::write(pluginsDir() + "/" + f, f.toUtf8());
    }
    w.pc->loadPlugins();
    const QByteArray text = kit::read(pluginsDir() + "/plugin-games.json");
    const QJsonObject root = QJsonDocument::fromJson(text).object();
    CHECK(root.value("format").toInt() == 1);
    files = root.value("files").toObject();
    CHECK(files.value("skyrim_tool.py").toObject().value("games").toArray().size() == 1);
    CHECK(files.value("every.py").toObject().value("games").toArray().isEmpty());
    CHECK(files.value("pair.py").toObject().value("games").toArray().size() == 2);
    CHECK(files.contains("gamefile.py"));
    CHECK(files.value("package").toObject().value("size").toInt() == 7);  // its __init__.py
    CHECK(files.value("other.py").toObject().value("games").toArray().isEmpty());
    // nothing changed: not written again
    const auto before = QFileInfo(pluginsDir() + "/plugin-games.json").lastModified();
    QThread::msleep(30);
    w.pc->loadPlugins();
    CHECK(QFileInfo(pluginsDir() + "/plugin-games.json").lastModified() == before);
  }
  // the next start, as an instance of another game: the tool for Skyrim only is left out
  {
    World w = world();
    qApp->setProperty("revampedInstanceGame", "Fallout 4");
    w.proxy->files = {pf("skyrim_tool.py"), pf("every.py")};
    int made = 0;
    w.proxy->makers[pf("skyrim_tool.py")] = [&] {
      ++made;
      return QList<QObject*>{make<Tool>("SkyrimTool")};
    };
    w.proxy->makers[pf("every.py")] = [&] {
      return QList<QObject*>{make<Tool>("EveryTool")};
    };
    // the files of the entries must be there with the sizes they had
    for (const QString& f : {"skyrim_tool.py", "every.py"}) {
      kit::write(pluginsDir() + "/" + f, f.toUtf8());
    }
    // a record the earlier run wrote, with these files' own sizes and times
    QJsonObject entries;
    for (const QString& f : {"skyrim_tool.py", "every.py"}) {
      QJsonObject e = files.value(f).toObject();
      const QFileInfo info(pluginsDir() + "/" + f);
      e["size"]     = static_cast<qint64>(info.size());
      e["modified"] = info.lastModified().toMSecsSinceEpoch();
      entries[f]    = e;
    }
    QJsonObject root;
    root["format"] = 1;
    root["files"]  = entries;
    kit::write(pluginsDir() + "/plugin-games.json", QJsonDocument(root).toJson());
    w.pc->loadPlugins();
    CHECK(made == 0 && w.pc->plugin("SkyrimTool") == nullptr);
    CHECK(w.pc->plugin("EveryTool") != nullptr);
    CHECK(has("not loaded: only for Skyrim Special Edition"));
    // changed since: loaded and looked at again
    kit::write(pluginsDir() + "/skyrim_tool.py", "now much longer than it was");
    w.pc->loadPlugins();
    CHECK(made == 1);
    // for the instance's own game: loaded (a record with the file's own size and time)
    qApp->setProperty("revampedInstanceGame", "Skyrim Special Edition");
    {
      QJsonObject e = files.value("skyrim_tool.py").toObject();
      const QFileInfo info(pf("skyrim_tool.py"));
      e["size"]     = static_cast<qint64>(info.size());
      e["modified"] = info.lastModified().toMSecsSinceEpoch();
      const QJsonObject record{{"format", 1}, {"files", QJsonObject{{"skyrim_tool.py", e}}}};
      kit::write(pf("plugin-games.json"), QJsonDocument(record).toJson());
    }
    w.pc->loadPlugins();
    CHECK(made >= 2);
    // in developer mode every plugin loads
    qApp->setProperty("revampedInstanceGame", "Fallout 4");
    GlobalSettings::setDeveloperMode(true);
    w.pc->loadPlugins();
    CHECK(w.pc->plugin("SkyrimTool") != nullptr);
    GlobalSettings::setDeveloperMode(false);
    kit::logLines().clear();
  }
}

// plugin-games.json where the plugins folder can't take it
void pluginGamesElsewhere()
{
  {
    // a record of a format this version doesn't know is read past
    World w = world();
    qApp->setProperty("revampedInstanceGame", "Fallout 4");
    kit::write(pf("plugin-games.json"), "{\"format\": 2, \"files\": {}}");
    w.pc->loadPlugins();
  }
  std::printf("-- plugin-games.json elsewhere\n");
  World w = world();
  // one more file for each step: the record changes, so it is written
  w.proxy->files = {pf("f0.py")};
  for (int i = 0; i < 4; ++i) {
    const QString name = QString("Tool%1").arg(i);
    w.proxy->makers[pf(QString("f%1.py").arg(i))] = [name] {
      return QList<QObject*>{make<Tool>(name)};
    };
    kit::write(pf(QString("f%1.py").arg(i)), name.toUtf8());
  }
  const QString primary = pf("plugin-games.json");
  const QByteArray key  = QCryptographicHash::hash(clean(pluginsDir()).toLower().toUtf8(),
                                                  QCryptographicHash::Sha1)
                              .toHex();
  const QString fallback =
      GlobalSettings::directory() + "/plugin-games-" + QString::fromLatin1(key.left(12)) + ".json";
  QFile::remove(fallback);

  // a folder where the file goes: it is written next to the global settings instead
  QDir().mkpath(primary + "/x");
  w.pc->loadPlugins();
  CHECK(QFileInfo(fallback).isFile());
  // ...and read from there: nothing changed, so nothing is written again
  const auto written = QFileInfo(fallback).lastModified();
  QThread::msleep(30);
  w.pc->loadPlugins();
  CHECK(w.pc->plugin("Tool0") != nullptr);
  CHECK(QFileInfo(fallback).lastModified() == written);
  // once the folder can take it again, the file moves back and the other goes (the record changed)
  QDir(primary).removeRecursively();
  w.proxy->files << pf("f1.py");
  w.pc->loadPlugins();
  CHECK(QFileInfo(primary).isFile() && !QFileInfo::exists(fallback));
  // neither can be written
  QFile::remove(primary);
  QDir().mkpath(primary + "/x");
  QDir().mkpath(fallback + "/x");
  w.proxy->files << pf("f2.py");
  w.pc->loadPlugins();
  CHECK(has("plugin-games.json could not be written"));
  QDir(primary).removeRecursively();
  QDir(fallback).removeRecursively();
  kit::logLines().clear();
}

// a game plugin of another game, stood in for by its description until it is needed
void gameStubs()
{
  std::printf("-- game stubs\n");
  World w = world();
  qApp->setProperty("revampedInstanceGame", "Fallout 4");
  auto* described = make<Game>("Starfield");
  const QJsonObject game = GameStub::describe(described);
  CHECK(!game.isEmpty());
  delete described;
  kit::write(pluginsDir() + "/skyrim.dll", "a library of Skyrim's");
  const QFileInfo info(pluginsDir() + "/skyrim.dll");
  QJsonObject entry;
  entry["path"]     = "skyrim.dll";
  entry["size"]     = static_cast<qint64>(info.size());
  entry["modified"] = info.lastModified().toMSecsSinceEpoch();
  entry["games"]    = QJsonArray();
  entry["game"]     = game;
  // another that is the instance's own game, one whose file changed, one with no game name
  kit::write(pluginsDir() + "/fallout.dll", "x");
  const QFileInfo fo(pluginsDir() + "/fallout.dll");
  QJsonObject own = entry;
  own["size"]     = static_cast<qint64>(fo.size());
  own["modified"] = fo.lastModified().toMSecsSinceEpoch();
  QJsonObject ownGame = game;
  ownGame["gameName"] = "Fallout 4";
  own["game"]         = ownGame;
  kit::write(pluginsDir() + "/changed.dll", "x");
  QJsonObject changed = entry;
  changed["size"]     = 999999;
  kit::write(pluginsDir() + "/nameless.dll", "x");
  QJsonObject nameless = entry;
  nameless["game"]     = QJsonObject{{"name", "x"}};
  QJsonObject root;
  root["format"] = 1;
  root["files"]  = QJsonObject{{"skyrim.dll", entry}, {"fallout.dll", own}, {"changed.dll", changed},
                               {"nameless.dll", nameless}, {"gone.dll", entry}};
  // a description whose name another plugin has: no stand-in, the DLL is tried
  kit::write(pluginsDir() + "/taken.dll", "x");
  const QFileInfo ti(pluginsDir() + "/taken.dll");
  QJsonObject taken = entry;
  taken["size"]     = static_cast<qint64>(ti.size());
  taken["modified"] = ti.lastModified().toMSecsSinceEpoch();
  QJsonObject takenGame = game;
  takenGame["name"]     = "Skyrim Special Edition";
  taken["game"]         = takenGame;
  QJsonObject all       = root.value("files").toObject();
  all["taken.dll"]      = taken;
  root["files"]         = all;
  kit::write(pluginsDir() + "/plugin-games.json", QJsonDocument(root).toJson());
  w.pc->loadPlugins();
  auto& pc = *w.pc;
  CHECK(has("failed to load plugin"));
  auto* stub = pc.game("Starfield");
  CHECK(stub != nullptr && qobject_cast<GameStub*>(dynamic_cast<QObject*>(stub)) != nullptr);
  CHECK(has("game plugin \"skyrim.dll\" for Starfield not loaded"));
  CHECK(pc.pluginFileNames().contains(clean(pluginsDir() + "/skyrim.dll")));
  // unloading a stand-in: it goes with its entry
  pc.unloadPlugin(clean(pluginsDir() + "/skyrim.dll"));
  CHECK(pc.game("Starfield") == nullptr);
  CHECK(!pc.pluginFileNames().contains(clean(pluginsDir() + "/skyrim.dll")));
  // the entry of a file that is still there stays in the file
  const QJsonObject after = QJsonDocument::fromJson(kit::read(pluginsDir() + "/plugin-games.json")).object();
  CHECK(after.value("files").toObject().contains("skyrim.dll"));
  kit::logLines().clear();
}

// an instance's game among the game plugins the container holds
void instances()
{
  std::printf("-- instances over the container's games\n");
  World w         = world();
  w.proxy->files  = {pf("instancegame.py")};
  w.proxy->makers[pf("instancegame.py")] = [] {
    return QList<QObject*>{make<Game>("InstanceGame")};
  };
  kit::write(pf("instancegame.py"), "game");
  w.pc->loadPlugins();
  MOBase::IPluginGame* game = nullptr;
  for (auto* g : w.pc->plugins<MOBase::IPluginGame>()) {
    if (g->gameName() == "InstanceGame") {
      game = g;
    }
  }
  CHECK(game != nullptr);

  const QString dir = g_root + "/instance-of-game";
  kit::write(dir + "/ModOrganizer.ini",
             "[General]\ngameName=InstanceGame\ngamePath=C:/games/instance\n");
  auto& manager                = InstanceManager::singleton();
  const PluginContainer& asRead = *w.pc;
  CHECK(manager.gamePluginForDirectory(dir, asRead) == game);
  CHECK(manager.gamePluginForDirectory(dir, *w.pc) == game);
  Instance instance(dir, false);
  // its plugin is found, and says no game is at that folder
  kit::logLines().clear();
  CHECK(instance.setup(*w.pc) == Instance::SetupResults::GameGone);
  CHECK(has("game plugin InstanceGame says dir C:/games/instance"));
  kit::logLines().clear();
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("plugincontainer_test");
  // a folder of its own each run: a plugin DLL a run still has loaded can't be removed
  g_root = kit::scratch("plugincontainer-" + QString::number(QCoreApplication::applicationPid()));
  g_app  = g_root + "/app";
  QDir().mkpath(g_app);
  kit::write(g_app + "/portable.txt", "x");
  GlobalSettings::setApplicationDirectory(g_app);
  PluginContainer::setApplicationDirectory(g_app);
  QDir().mkpath(g_root + "/data");
  registerSlots(std::make_index_sequence<16>{});
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      g_dlls = QString::fromLocal8Bit(argv[i + 2]) + "/qtplugins";
    }
  }

  noHost();
  registering();
  proxying();
  realDlls();
  fomodRecovery();
  folder();
  loadCheck();
  throwingFile();
  pluginGames();
  pluginGamesElsewhere();
  gameStubs();
  instances();
  return kit::finish("plugincontainer_test");
}

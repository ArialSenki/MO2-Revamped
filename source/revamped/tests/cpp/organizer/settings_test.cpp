// MO2 Revamped: tests for settings.cpp (not shipped): every settings group (Game, Geometry,
// Widgets, Colors, Plugins, Paths, Network, Nexus, Steam, Interface, Diagnostics) and the
// instance-wide settings, on ini files in a temporary folder. The global settings' folder is
// moved there (GlobalSettings::setApplicationDirectory) and Qt's test mode keeps the
// non-portable path out of the user's AppData; the Windows credentials use a prefix of this
// test's own and are removed at the end; the shell call that registers nxm links is replaced.
// InstanceManager and SelfUpdater are stand-ins (settings.cpp only asks them for a path and
// the channel of the build). Widgets run on the private desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests settings_test
#include "settings.h"

#include "instancemanager.h"
#include "selfupdater.h"
#include "serverinfo.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "../shell_seam.h"

#include <expanderwidget.h>
#include <iplugingame.h>
#include <questionboxmemory.h>
#include <utility.h>

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QSettings>
#include <QDockWidget>
#include <QGuiApplication>
#include <QHeaderView>
#include <QMainWindow>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSignalSpy>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTest>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>

#include <chrono>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- what settings.cpp asks of the rest of the program

static QString g_instanceRoot;
static UpdateChannel g_buildChannel = UpdateChannel::Stable;

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return g_instanceRoot;
}

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return g_buildChannel;
}

namespace
{
QString g_scratch;
int g_shellCalls = 0;
QString g_shellParameters;
QString g_shellFile;
bool g_shellWorks = true;

BOOL WINAPI fakeShellExecute(SHELLEXECUTEINFOW* info)
{
  ++g_shellCalls;
  g_shellFile       = QString::fromWCharArray(info->lpFile);
  g_shellParameters = QString::fromWCharArray(info->lpParameters);
  if (!g_shellWorks) {
    ::SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
  }
  info->hProcess = nullptr;
  return TRUE;
}

class Game : public uitest::FakeGame
{
public:
  QString m_short = "skyrimse";
  QString m_nexus = "skyrimspecialedition";
  QString m_steam = "489830";
  QStringList m_valid;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return m_nexus; }
  QString steamAPPId() const override { return m_steam; }
  QStringList validShortNames() const override { return m_valid; }
};

class Plug : public uitest::FakePlugin
{
public:
  QString m_name;
  QList<PluginSetting> m_settings;
  explicit Plug(QString name, QList<PluginSetting> s = {})
      : m_name(std::move(name)), m_settings(std::move(s))
  {}
  QString name() const override { return m_name; }
  QList<PluginSetting> settings() const override { return m_settings; }
};

// a line of the log, or the whole log when it isn't there
bool seen(const char* text)
{
  const bool found = kit::logHas(text, false);
  if (!found) {
    for (const auto& line : kit::logLines()) {
      std::printf("  log: %s\n", line.c_str());
    }
  }
  kit::logLines().clear();
  return found;
}

QString ini(const QString& name)
{
  return g_scratch + "/" + name + ".ini";
}

QByteArray readIni(const QString& path)
{
  return kit::read(path);
}

// what the file holds once the settings have written it
QByteArray readIni(const Settings& s, const QString& path)
{
  s.sync();
  return kit::read(path);
}

// ---- Settings itself

void startupAndUpdates()
{
  // no instance yet
  CHECK(Settings::maybeInstance() == nullptr);
  bool threw = false;
  try {
    Settings::instance();
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);
  CHECK(Settings::defaultInterfaceStyleName() == "dark.qss");

  const QString path = ini("updates");
  Settings s(path, false);
  CHECK(Settings::maybeInstance() == nullptr);
  CHECK(QDir::fromNativeSeparators(s.filename()) == QDir::fromNativeSeparators(path));
  CHECK(!s.version());
  CHECK(s.firstStart());

  // a first start only stores the version
  s.processUpdates(QVersionNumber(2, 5, 0), QVersionNumber(2, 4, 0));
  CHECK(s.version() == QVersionNumber(2, 5));
  CHECK(!kit::logHas("updating from"));

  // after it: the old switches of the me3 and Mod Engine 2 betas are removed
  s.setFirstStart(false);
  CHECK(!s.firstStart());
  s.setInstanceValue("Settings/beta_features", true);
  s.setInstanceValue("Settings/beta_me3", true);
  s.setInstanceValue("Settings/revamped_mode_launcher", "x");
  s.setInstanceValue("Settings/unrelated", 5);
  s.processUpdates(QVersionNumber(2, 5, 0), QVersionNumber(2, 5, 0));
  CHECK(!kit::logHas("updating from"));
  const QString text = readIni(s, path);
  CHECK(!text.contains("beta_features") && !text.contains("beta_me3") &&
        !text.contains("revamped_mode_launcher"));
  CHECK(text.contains("unrelated"));

  // a new version: the version is stored in all cases
  s.processUpdates(QVersionNumber(2, 6, 0), QVersionNumber(2, 5, 0));
  CHECK(kit::logHas("updating from 2.5.0 to 2.6.0"));
  CHECK(s.version() == QVersionNumber(2, 6));
}

void generalValues()
{
  Settings s(ini("general"), false);

  CHECK(s.checkForUpdates());
  s.setCheckForUpdates(false);
  CHECK(!s.checkForUpdates());

  // the update channel: stored, then the older switch, then the build's
  g_buildChannel = UpdateChannel::Beta;
  CHECK(s.updateChannel() == UpdateChannel::Beta);
  g_buildChannel = UpdateChannel::Dev;
  CHECK(s.updateChannel() == UpdateChannel::Dev);
  g_buildChannel = UpdateChannel::Stable;
  CHECK(s.updateChannel() == UpdateChannel::Stable);
  s.setInstanceValue("Settings/use_prereleases", true);
  CHECK(s.updateChannel() == UpdateChannel::Beta);   // only a stable build follows it
  g_buildChannel = UpdateChannel::Dev;
  CHECK(s.updateChannel() == UpdateChannel::Dev);
  g_buildChannel = UpdateChannel::Stable;
  s.setUpdateChannel(UpdateChannel::Dev);
  CHECK(s.updateChannel() == UpdateChannel::Dev);
  CHECK(!readIni(s, ini("general")).contains("use_prereleases"));
  s.setUpdateChannel(UpdateChannel::Stable);
  CHECK(s.updateChannel() == UpdateChannel::Stable);
  s.setInstanceValue("Settings/update_channel", 9);   // not a channel: the build's
  CHECK(s.updateChannel() == UpdateChannel::Stable);

  // a release build keeps a chosen Beta channel (what a beta user who picked it gets
  // after moving to 2.0.0); with nothing chosen it hears of releases only
  g_buildChannel = UpdateChannel::Stable;
  s.setInstanceValue("Settings/update_channel", 1);
  CHECK(s.updateChannel() == UpdateChannel::Beta);
  {
    Settings fresh(ini("channel-fresh"), false);
    CHECK(fresh.updateChannel() == UpdateChannel::Stable);
  }

  CHECK(s.skippedUpdate().isEmpty());
  s.setSkippedUpdate("v1.2.3");
  CHECK(s.skippedUpdate() == "v1.2.3");
  s.setSkippedUpdate("");
  CHECK(s.skippedUpdate().isEmpty());

  CHECK(s.profileLocalInis());
  s.setProfileLocalInis(false);
  CHECK(!s.profileLocalInis());
  CHECK(!s.profileLocalSaves());
  s.setProfileLocalSaves(true);
  CHECK(s.profileLocalSaves());
  CHECK(s.eldenRingDefaultSaveMode() == "profile");
  s.setEldenRingDefaultSaveMode("global");
  CHECK(s.eldenRingDefaultSaveMode() == "global");
  CHECK(!s.profileArchiveInvalidation());
  s.setProfileArchiveInvalidation(true);
  CHECK(s.profileArchiveInvalidation());
  CHECK(s.useSplash());
  CHECK(s.refreshThreadCount() == 10);
  s.setInstanceValue("Settings/refresh_thread_count", 3);
  CHECK(s.refreshThreadCount() == 3);

  // the blacklist of programs the lock ignores
  CHECK(s.executablesBlacklist().contains("Chrome.exe"));
  CHECK(s.isExecutableBlacklisted("chrome.EXE"));
  CHECK(!s.isExecutableBlacklisted("notepad.exe"));
  s.setExecutablesBlacklist("a.exe; ;B.exe;");
  CHECK(s.isExecutableBlacklisted("b.exe"));
  CHECK(!s.isExecutableBlacklisted(""));   // an empty entry matches nothing
  s.setExecutablesBlacklist("");
  CHECK(!s.isExecutableBlacklisted("chrome.exe"));

  CHECK(s.skipFileSuffixes() == QStringList({".mohidden"}));
  s.setSkipFileSuffixes({".a", ".b"});
  CHECK(s.skipFileSuffixes() == QStringList({".a", ".b"}));
  CHECK(s.skipDirectories() == QStringList({".git"}));
  s.setSkipDirectories({"x", "y"});
  CHECK(s.skipDirectories() == QStringList({"x", "y"}));
  CHECK(!s.archiveParsing());
  s.setArchiveParsing(true);
  CHECK(s.archiveParsing());

  CHECK(s.removedPluginExecutables().isEmpty());
  s.setRemovedPluginExecutables({"One", "Two"});
  CHECK(s.removedPluginExecutables() == QStringList({"One", "Two"}));
  s.setRemovedPluginExecutables({});
  CHECK(s.removedPluginExecutables().isEmpty());
  CHECK(!readIni(s, ini("general")).contains("removed_plugin_executables"));

  CHECK(!s.keepBackupOnInstall());
  s.setKeepBackupOnInstall(true);
  CHECK(s.keepBackupOnInstall());

  // the groups, through the const and the non-const accessors
  const Settings& c = s;
  CHECK(&s.game() == &c.game());
  CHECK(&s.geometry() == &c.geometry());
  CHECK(&s.widgets() == &c.widgets());
  CHECK(&s.colors() == &c.colors());
  CHECK(&s.plugins() == &c.plugins());
  CHECK(&s.paths() == &c.paths());
  CHECK(&s.network() == &c.network());
  CHECK(&s.nexus() == &c.nexus());
  CHECK(&s.steam() == &c.steam());
  CHECK(&s.interface() == &c.interface());
  CHECK(&s.diagnostics() == &c.diagnostics());

  // what the global file's value was becomes the instance's, once
  const QVariant none = s.instanceValue("General/scale_key", "scale_key");
  CHECK(!none.isValid());
  GlobalSettings::setValue("scale_key", 7);
  const QVariant moved = s.instanceValue("General/scale_key", "scale_key");
  CHECK(moved.toInt() == 7);
  CHECK(!GlobalSettings::value("scale_key").isValid());   // gone from the global file
  GlobalSettings::setValue("scale_key", 9);
  const QVariant kept = s.instanceValue("General/scale_key", "scale_key");
  CHECK(kept.toInt() == 7);   // the instance's own wins
  CHECK(!GlobalSettings::value("scale_key").isValid());
  s.setInstanceValue("General/scale_key", 11);
  CHECK(s.instanceValue("General/scale_key", "scale_key").toInt() == 11);
}

void executables()
{
  Settings s(ini("executables"), false);
  using Map = std::map<QString, QVariant>;
  CHECK(s.executables().empty());

  std::vector<Map> two = {{{"title", "A"}, {"binary", "a.exe"}},
                          {{"title", "B"}, {"binary", "b.exe"}, {"custom", true}}};
  s.setExecutables(two);
  CHECK(s.executables() == two);
  s.setExecutables(two);   // no change
  CHECK(s.executables() == two);

  // an entry's key that the new one lacks (the legacy "custom") doesn't stay
  std::vector<Map> noCustom = {{{"title", "A"}, {"binary", "a.exe"}},
                               {{"title", "B"}, {"binary", "b.exe"}}};
  s.setExecutables(noCustom);
  CHECK(s.executables() == noCustom);
  CHECK(!readIni(s, ini("executables")).contains("custom="));

  // fewer entries: the section is cleared first
  std::vector<Map> one = {{{"title", "A"}, {"binary", "a.exe"}}};
  s.setExecutables(one);
  CHECK(s.executables() == one);

  // more entries, with the same keys
  s.setExecutables(two);
  CHECK(s.executables() == two);
  s.setExecutables({});
  CHECK(s.executables().empty());
}

void syncAndDump()
{
  // a normal one
  {
    Settings s(ini("sync"), false);
    s.setCheckForUpdates(true);
    CHECK(s.sync() == QSettings::NoError);
    CHECK(s.iniStatus() == QSettings::NoError);
  }

  // an ini Qt calls malformed is reported by iniStatus() but sync() says it is fine
  kit::write(ini("malformed"), "[Settings]\nthis line has no equals sign\nok=1\n");
  {
    Settings s(ini("malformed"), false);
    s.checkForUpdates();
    CHECK(s.iniStatus() == QSettings::FormatError);
    CHECK(s.sync() == QSettings::NoError);
  }
  // a file with a broken section that can't be written: the change isn't saved, and
  // sync() says so
  kit::write(ini("broken"), "[Settings]\ncheck_for_updates=true\n[broken\n");
  {
    Settings s(ini("broken"), false);
    s.setCheckForUpdates(false);
    QFile::setPermissions(ini("broken"), QFile::ReadOwner | QFile::ReadUser);
    CHECK(s.sync() == QSettings::AccessError);
    CHECK(kit::read(ini("broken")).contains("check_for_updates=true"));
    QFile::setPermissions(ini("broken"), QFile::ReadOwner | QFile::WriteOwner);
  }

  // one that can't be written: any other status comes back as it is
  kit::write(ini("readonly"), "[Settings]\ncheck_for_updates=true\n");
  {
    QFile::setPermissions(ini("readonly"), QFile::ReadOwner);
    Settings s(ini("readonly"), false);
    s.setCheckForUpdates(false);
    CHECK(s.sync() == QSettings::AccessError);
    // still failing: said again, with or without a new change
    CHECK(s.sync() == QSettings::AccessError);
    s.setInstanceValue("Settings/second", "kept");
    CHECK(s.sync() == QSettings::AccessError);
    QFile::setPermissions(ini("readonly"), QFile::ReadOwner | QFile::WriteOwner);
    // writable again: what was pending is written, and no more error
    CHECK(s.sync() == QSettings::NoError);
    const QString saved = kit::read(ini("readonly"));
    CHECK(saved.contains("check_for_updates=false"));
    CHECK(saved.contains("second=kept"));
    CHECK(s.sync() == QSettings::NoError);
    // and failing again is said again
    QFile::setPermissions(ini("readonly"), QFile::ReadOwner);
    s.setCheckForUpdates(true);
    CHECK(s.sync() == QSettings::AccessError);
    QFile::setPermissions(ini("readonly"), QFile::ReadOwner | QFile::WriteOwner);
    CHECK(s.sync() == QSettings::NoError);
  }

  // a malformed ini that can't be written either: the write error isn't hidden
  kit::write(ini("badreadonly"), "[Settings]\nthis line has no equals sign\nok=1\n");
  {
    QFile::setPermissions(ini("badreadonly"), QFile::ReadOwner);
    Settings s(ini("badreadonly"), false);
    s.setCheckForUpdates(false);
    CHECK(s.sync() == QSettings::AccessError);
    CHECK(s.sync() == QSettings::AccessError);
    QFile::setPermissions(ini("badreadonly"), QFile::ReadOwner | QFile::WriteOwner);
    CHECK(s.sync() == QSettings::NoError);
  }

  // dump logs the settings of the group, without the ones that are secret
  Settings s(ini("dump"), false);
  s.setInstanceValue("Settings/visible", "shown");
  s.setInstanceValue("Settings/username", "hidden");
  s.setInstanceValue("Settings/nexus_api_key", "hidden");
  g_instanceRoot = g_scratch + "/instances-none";
  s.dump();
  CHECK(kit::logHas("  . visible=shown", false));
  CHECK(!kit::logHas("hidden", false));
  CHECK(kit::logHas("servers:", false));
  CHECK(kit::logHas("nxm ini not found", true));
}

void gameSettings()
{
  Settings s(ini("game"), false);
  auto& g = s.game();
  CHECK(g.plugin() == nullptr);
  Game game;
  s.managedGameChanged(&game);
  CHECK(g.plugin() == &game);
  CHECK(g.forceEnableCoreFiles());
  g.setForceEnableCoreFiles(false);
  CHECK(!g.forceEnableCoreFiles());
  // a real deployment unless "classic" is written; an old "vfs" counts as real
  // (a game that has it off until it is turned on: only "real" counts)
  CHECK(g.realDeployment() && !g.realDeployment(false));
  g.setRealDeployment(false);
  CHECK(!g.realDeployment() && !g.realDeployment(false));
  g.setRealDeployment(true);
  CHECK(g.realDeployment() && g.realDeployment(false));
  g.setRealDeployment(true);
  {
    // what an earlier test build's switch wrote, and "classic" by hand
    {
      QSettings raw(ini("deployment"), QSettings::IniFormat);
      raw.setValue("Settings/deployment", "vfs");
    }
    Settings old(ini("deployment"), false);
    CHECK(old.game().realDeployment());
    {
      QSettings raw(ini("deployment2"), QSettings::IniFormat);
      raw.setValue("Settings/deployment", "Classic");
    }
    Settings classic(ini("deployment2"), false);
    CHECK(!classic.game().realDeployment());
  }
  CHECK(!g.directory());
  g.setDirectory("C:/Games/Skyrim");
  CHECK(g.directory() == "C:\\Games\\Skyrim");   // stored with native separators
  CHECK(!g.name());
  g.setName("Skyrim Special Edition");
  CHECK(g.name() == "Skyrim Special Edition");
  CHECK(!g.edition());
  g.setEdition("Steam");
  CHECK(g.edition() == "Steam");
  CHECK(!g.selectedProfileName());
  g.setSelectedProfileName("Perfil \xC3\xB1");
  CHECK(g.selectedProfileName() == QString::fromUtf8("Perfil \xC3\xB1"));
  s.managedGameChanged(nullptr);
  CHECK(g.plugin() == nullptr);
}

// ---- widgets: geometry, state, visibility, docks

void waitForTimers()
{
  QTest::qWait(320);
}

void geometryBasics()
{
  Settings s(ini("geometry"), false);
  auto& geo = s.geometry();

  // nothing saved yet
  QMainWindow w;
  w.setObjectName("MainWindow");
  CHECK(!geo.restoreGeometry(&w));
  CHECK(!geo.restoreState(&w));
  QWidget parent;
  parent.setObjectName("HeaderParent");
  auto* headerPtr = new QHeaderView(Qt::Horizontal, &parent);
  QHeaderView& header = *headerPtr;
  CHECK(!geo.restoreState(&header));
  QSplitter splitter;
  splitter.setObjectName("Splitter");
  CHECK(!geo.restoreState(&splitter));
  QToolButton button;
  QWidget content;
  button.setObjectName("ExpanderButton");
  MOBase::ExpanderWidget expander(&button, &content);
  CHECK(!geo.restoreState(&expander));
  CHECK(!geo.restoreVisibility(&content));
  CHECK(geo.restoreVisibility(&content, true));
  CHECK(content.isVisibleTo(&parent) || !content.isHidden());
  w.setCentralWidget(new QWidget(&w));
  CHECK(geo.modInfoTabOrder().isEmpty());

  // saving and restoring
  w.resize(500, 400);
  w.show();
  geo.saveGeometry(&w);
  geo.saveState(&w);
  QMainWindow w2;
  w2.setObjectName("MainWindow");
  CHECK(geo.restoreGeometry(&w2));
  CHECK(geo.restoreState(&w2));
  waitForTimers();   // the check that it is on screen

  header.setStretchLastSection(true);
  geo.saveState(&header);
  CHECK(geo.restoreState(&header));
  splitter.addWidget(new QWidget);
  splitter.addWidget(new QWidget);
  geo.saveState(&splitter);
  CHECK(geo.restoreState(&splitter));
  expander.toggle(true);
  geo.saveState(&expander);
  expander.toggle(false);
  CHECK(geo.restoreState(&expander));
  CHECK(expander.opened());

  content.show();
  geo.saveVisibility(&content);
  content.hide();
  CHECK(geo.restoreVisibility(&content));
  CHECK(!content.isHidden());

  // the layout of the command bar, and what to do about it once
  CHECK(!geo.fluentToolbarApplied());
  s.setInstanceValue("Geometry/fluent_toolbar_v4", true);
  geo.setFluentToolbarApplied(true);
  CHECK(geo.fluentToolbarApplied());
  CHECK(!readIni(s, ini("geometry")).contains("fluent_toolbar_v4=true"));
  geo.setFluentToolbarApplied(false);
  CHECK(!geo.fluentToolbarApplied());
  CHECK(!geo.downloadColumnsCompacted());
  geo.setDownloadColumnsCompacted(true);
  CHECK(geo.downloadColumnsCompacted());
  CHECK(!geo.pluginColumnsRemeasured());
  geo.setPluginColumnsRemeasured(true);
  CHECK(geo.pluginColumnsRemeasured());

  geo.setModInfoTabOrder("Text Images  Conflicts");
  CHECK(geo.modInfoTabOrder() == QStringList({"Text", "Images", "Conflicts"}));
  CHECK(!geo.centerDialogs());
  geo.setCenterDialogs(true);
  CHECK(geo.centerDialogs());

  // a reset is asked for, and done when the program ends
  geo.resetIfNeeded();
  CHECK(readIni(s, ini("geometry")).contains("[Geometry]"));
  geo.requestReset();
  geo.resetIfNeeded();
  CHECK(!readIni(s, ini("geometry")).contains("[Geometry]"));
}

void toolbarsAndDocks()
{
  Settings s(ini("docks"), false);
  auto& geo = s.geometry();

  QMainWindow w;
  w.setObjectName("DocksWindow");
  w.setCentralWidget(new QWidget(&w));
  auto* tb1 = new QToolBar("one", &w);
  tb1->setObjectName("tb1");
  auto* tb2 = new QToolBar("two", &w);
  tb2->setObjectName("tb2");
  w.addToolBar(tb1);
  w.addToolBar(tb2);
  auto* left = new QDockWidget("left", &w);
  left->setObjectName("left");
  left->setWidget(new QWidget);
  auto* bottom = new QDockWidget("bottom", &w);
  bottom->setObjectName("bottom");
  bottom->setWidget(new QWidget);
  w.addDockWidget(Qt::LeftDockWidgetArea, left);
  w.addDockWidget(Qt::BottomDockWidgetArea, bottom);
  w.resize(900, 700);
  w.show();

  // nothing stored: toolbars and docks stay as they are
  geo.restoreToolbars(&w);
  geo.restoreDocks(&w);
  waitForTimers();

  // a window with no toolbars saves none
  QMainWindow bare;
  bare.setObjectName("Bare");
  geo.saveToolbars(&bare);
  CHECK(!readIni(s, ini("docks")).contains("toolbar_size"));

  tb1->setIconSize(QSize(24, 24));
  tb1->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  tb2->hide();
  geo.saveToolbars(&w);
  geo.saveDocks(&w);
  tb1->setIconSize(QSize(48, 48));
  tb2->show();
  geo.restoreToolbars(&w);
  CHECK(tb1->iconSize() == QSize(24, 24));
  CHECK(tb1->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
  CHECK(tb2->isHidden());

  // only the size or only the style stored
  s.setInstanceValue("Geometry/toolbar_size", QSize(20, 20));
  QSettings raw(ini("docks"), QSettings::IniFormat);
  raw.remove("Geometry/toolbar_button_style");
  raw.sync();
  geo.restoreToolbars(&w);
  CHECK(tb1->iconSize() == QSize(20, 20));

  geo.restoreDocks(&w);
  waitForTimers();
  CHECK(readIni(s, ini("docks")).contains("MainWindow_docks_left_size"));
}

void windowPlacement()
{
  Settings s(ini("placement"), false);
  auto& geo = s.geometry();
  const QRect area = QGuiApplication::primaryScreen()->availableGeometry();

  auto place = [&](QWidget& w, const QRect& r) {
    w.setGeometry(r);
    waitForTimers();
  };

  // saved geometry first, then moved to where each case of the check wants it
  QMainWindow saved;
  saved.setObjectName("Placed");
  saved.resize(400, 300);
  geo.saveGeometry(&saved);

  // way off every screen: moved to the main monitor's centre
  {
    QMainWindow w;
    w.setObjectName("Placed");
    w.show();
    CHECK(geo.restoreGeometry(&w));
    w.setGeometry(-30000, -30000, 400, 300);
    waitForTimers();
    CHECK(kit::logHas("is offscreen, moving to main monitor"));
    CHECK(w.geometry().intersects(area));
  }

  // fully on the screen: left alone
  {
    QMainWindow w;
    w.setObjectName("Placed");
    w.show();
    CHECK(geo.restoreGeometry(&w));
    const QRect where(area.left() + 80, area.top() + 80, 300, 200);
    place(w, where);
    CHECK(!kit::logHas("partly off its screen"));
    CHECK(w.geometry().intersects(where));
  }

  // partly off the screen: moved in
  {
    QMainWindow w;
    w.setObjectName("Placed");
    w.show();
    CHECK(geo.restoreGeometry(&w));
    place(w, QRect(area.right() - 100, area.bottom() - 100, 400, 300));
    CHECK(kit::logHas("was partly off its screen"));
    CHECK(area.contains(w.frameGeometry()));
  }

  // larger than the screen: made smaller too
  {
    QMainWindow w;
    w.setObjectName("Placed");
    w.show();
    CHECK(geo.restoreGeometry(&w));
    place(w, QRect(area.left() + 30, area.top() + 30, area.width() + 600, area.height() + 400));
    CHECK(kit::logHas("was partly off its screen"));
    CHECK(w.frameGeometry().width() <= area.width());
  }

  // its centre is on no screen but the window reaches into one: the window's own screen
  {
    QMainWindow w;
    w.setObjectName("Placed");
    w.show();
    CHECK(geo.restoreGeometry(&w));
    const int width = area.width() * 9 / 10;   // windows don't get much wider than the screen
    place(w, QRect(area.left() - width * 3 / 4, area.top() + 60, width, 300));
    const bool moved = seen("was partly off its screen");
    CHECK(moved);
    CHECK(area.contains(w.frameGeometry()));
    if (!area.contains(w.frameGeometry())) {
      std::printf("  frame %d,%d %dx%d area %d,%d %dx%d\n", w.frameGeometry().x(), w.frameGeometry().y(),
                  w.frameGeometry().width(), w.frameGeometry().height(), area.x(), area.y(), area.width(),
                  area.height());
    }
  }

  // maximized, minimized or full screen windows are left to the system: one that was
  // saved maximized is restored so
  {
    QMainWindow big;
    big.setObjectName("PlacedBig");
    big.showMaximized();
    waitForTimers();
    geo.saveGeometry(&big);
    kit::logHas("", true);
    QMainWindow w;
    w.setObjectName("PlacedBig");
    CHECK(geo.restoreGeometry(&w));
    w.show();
    waitForTimers();
    CHECK(w.isMaximized());
    CHECK(!seen("partly off its screen"));
  }

  // dialogs: the same, and centred on their parent when asked
  {
    QDialog d;
    d.setObjectName("PlacedDialog");
    geo.saveGeometry(&d);
    QWidget parent;
    parent.setGeometry(area.left() + 100, area.top() + 100, 500, 400);
    parent.show();
    QDialog restored(&parent);
    restored.setObjectName("PlacedDialog");
    restored.resize(200, 100);
    CHECK(geo.restoreGeometry(&restored));
    waitForTimers();

    geo.setCenterDialogs(true);
    QDialog centred(&parent);
    centred.setObjectName("PlacedDialog");
    centred.resize(200, 100);
    CHECK(geo.restoreGeometry(&centred));
    CHECK(centred.geometry().center() == parent.geometry().center() ||
          (centred.geometry().center() - parent.geometry().center()).manhattanLength() <= 2);
    waitForTimers();

    // no parent of its own: the active window, which can be none
    QDialog loose;
    loose.setObjectName("PlacedDialog");
    CHECK(geo.restoreGeometry(&loose));

    // a parent that is not shown doesn't move it
    QWidget hidden;
    QDialog under(&hidden);
    under.setObjectName("PlacedDialog");
    under.move(5, 7);
    CHECK(geo.restoreGeometry(&under));
    waitForTimers();

    // the dialog never saved: reported, not centred
    QDialog never;
    never.setObjectName("NeverSaved");
    CHECK(!geo.restoreGeometry(&never));
    geo.setCenterDialogs(false);
  }
}

void monitors()
{
  Settings s(ini("monitors"), false);
  auto& geo = s.geometry();

  QMainWindow w;
  w.setObjectName("MonitorWindow");
  // no native window yet, so no screen to save
  geo.saveMainWindowMonitor(&w);
  CHECK(!readIni(s, ini("monitors")).contains("MainWindow_monitor"));
  w.show();
  w.winId();
  geo.saveMainWindowMonitor(&w);
  CHECK(readIni(s, ini("monitors")).contains("MainWindow_monitor=0"));

  QWidget other;
  other.resize(200, 100);
  geo.centerOnMainWindowMonitor(&other);   // the monitor saved
  const QRect screen = QGuiApplication::primaryScreen()->geometry();
  CHECK(other.geometry().center() == screen.center() ||
        (other.geometry().center() - screen.center()).manhattanLength() <= 2);

  s.setInstanceValue("Geometry/MainWindow_monitor", 9);   // gone: the primary screen
  other.move(0, 0);
  geo.centerOnMainWindowMonitor(&other);
  CHECK((other.geometry().center() - screen.center()).manhattanLength() <= 2);
  s.setInstanceValue("Geometry/MainWindow_monitor", -1);
  other.move(0, 0);
  geo.centerOnMainWindowMonitor(&other);
  CHECK((other.geometry().center() - screen.center()).manhattanLength() <= 2);

  // MO2 Revamped: the monitor of the last main window, for every instance
  CHECK(GlobalSettings::lastMainWindowScreen() ==
        QGuiApplication::primaryScreen()->name());
  const QRect first(0, 0, 1920, 1040), second(1920, 200, 2560, 1400);
  // the same place from the corner of the other monitor
  CHECK(GeometrySettings::placedOnScreen(QRect(100, 50, 800, 600), first, second) ==
        QRect(2020, 250, 800, 600));
  // larger than the monitor: made to fit it
  CHECK(GeometrySettings::placedOnScreen(QRect(2020, 250, 2400, 1300), second, first) ==
        QRect(0, 0, 1920, 1040));
  // past the far edge: moved back inside
  CHECK(GeometrySettings::placedOnScreen(QRect(4000, 1300, 800, 600), second, first) ==
        QRect(1120, 440, 800, 600));
  // on that monitor already, or the monitor gone or never saved: left alone
  QWidget window;
  window.setGeometry(screen.left() + 40, screen.top() + 40, 300, 200);
  const QRect before = window.geometry();
  GeometrySettings::moveToLastScreen(&window);
  CHECK(window.geometry() == before);
  // a widget with no window geometry of its own goes by where it is
  QWidget parent;
  QWidget child(&parent);
  child.setGeometry(screen.left() + 10, screen.top() + 10, 100, 80);
  const QRect inside = child.geometry();
  GeometrySettings::moveToLastScreen(&child);
  CHECK(child.geometry() == inside);
  // the last main window was on another monitor: the same place from its corner
  QScreen* other_screen = QGuiApplication::screens().value(1);
  CHECK(other_screen != nullptr && other_screen->name() == "second");
  const QRect from = QGuiApplication::primaryScreen()->availableGeometry();
  const QRect to   = other_screen->availableGeometry();
  GlobalSettings::setLastMainWindowScreen("second");
  GeometrySettings::moveToLastScreen(&window);
  CHECK(window.geometry() == GeometrySettings::placedOnScreen(before, from, to));
  CHECK(to.contains(window.geometry()));
  // a maximized window is maximized there too
  QWidget large;
  large.setGeometry(before);
  large.setWindowState(Qt::WindowMaximized);
  GeometrySettings::moveToLastScreen(&large);
  CHECK(large.windowState().testFlag(Qt::WindowMaximized));
  // one off every monitor is brought onto it
  window.setGeometry(9000, 9000, 300, 200);
  GeometrySettings::moveToLastScreen(&window);
  CHECK(to.contains(window.geometry()));
  window.setGeometry(before);
  GlobalSettings::setLastMainWindowScreen("a monitor that is gone");
  GeometrySettings::moveToLastScreen(&window);
  CHECK(window.geometry() == before);
  geo.centerOnMainWindowMonitor(&other);
  GlobalSettings::setLastMainWindowScreen(QString());
  GeometrySettings::moveToLastScreen(&window);
  CHECK(window.geometry() == before);
}

class TreeFixture
{
public:
  QStandardItemModel model;
  QTreeView view;
  QStandardItem *a, *b, *c;

  TreeFixture()
  {
    view.setObjectName("Tree");
    a = new QStandardItem("A");
    b = new QStandardItem("B");
    c = new QStandardItem("C");
    for (auto* i : {a, b, c}) {
      i->setCheckable(true);
    }
    model.appendRow(a);
    a->appendRow(b);
    model.appendRow(c);
    view.setModel(&model);
  }
};

void widgetSettings()
{
  Settings s(ini("widgets"), false);
  auto& w = s.widgets();

  // tree check states
  TreeFixture t;
  t.b->setCheckState(Qt::Checked);
  w.saveTreeCheckState(&t.view);
  t.b->setCheckState(Qt::Unchecked);
  w.restoreTreeCheckState(&t.view);
  CHECK(t.b->checkState() == Qt::Checked);
  // another number of items: nothing is restored
  t.model.appendRow(new QStandardItem("D"));
  t.b->setCheckState(Qt::Unchecked);
  w.restoreTreeCheckState(&t.view);
  CHECK(t.b->checkState() == Qt::Unchecked);
  // never saved
  TreeFixture fresh;
  fresh.view.setObjectName("OtherTree");
  w.restoreTreeCheckState(&fresh.view);
  w.restoreTreeExpandState(&fresh.view);

  // tree expand states
  fresh.view.setObjectName("ExpandTree");
  fresh.view.expand(fresh.model.indexFromItem(fresh.a));
  w.saveTreeExpandState(&fresh.view);
  fresh.view.collapseAll();
  w.restoreTreeExpandState(&fresh.view);
  CHECK(fresh.view.isExpanded(fresh.model.indexFromItem(fresh.a)));
  CHECK(!fresh.view.isExpanded(fresh.model.indexFromItem(fresh.c)));

  // the program Run starts
  CHECK(!w.selectedProgram());
  w.setSelectedProgram("SKSE");
  CHECK(w.selectedProgram() == "SKSE");

  // combo boxes and tabs
  QComboBox combo;
  combo.setObjectName("Combo");
  combo.addItems({"x", "y", "z"});
  CHECK(!w.index(&combo));
  w.restoreIndex(&combo);                // nothing, nothing to restore
  CHECK(combo.currentIndex() == 0);
  w.restoreIndex(&combo, 2);             // the default
  CHECK(combo.currentIndex() == 2);
  combo.setCurrentIndex(1);
  w.saveIndex(&combo);
  CHECK(w.index(&combo) == 1);
  combo.setCurrentIndex(0);
  w.restoreIndex(&combo, 2);
  CHECK(combo.currentIndex() == 1);

  QTabWidget tabs;
  tabs.setObjectName("Tabs");
  tabs.addTab(new QWidget, "1");
  tabs.addTab(new QWidget, "2");
  CHECK(!w.index(&tabs));
  w.restoreIndex(&tabs);
  w.restoreIndex(&tabs, 1);
  CHECK(tabs.currentIndex() == 1);
  tabs.setCurrentIndex(0);
  w.saveIndex(&tabs);
  CHECK(w.index(&tabs) == 0);
  tabs.setCurrentIndex(1);
  w.restoreIndex(&tabs);
  CHECK(tabs.currentIndex() == 0);

  // check boxes
  QPushButton check;
  check.setObjectName("Check");
  check.setCheckable(true);
  CHECK(!w.checked(&check));
  w.restoreChecked(&check);
  CHECK(!check.isChecked());
  w.restoreChecked(&check, true);
  CHECK(check.isChecked());
  check.setChecked(false);
  w.saveChecked(&check);
  CHECK(w.checked(&check) == false);
  check.setChecked(true);
  w.restoreChecked(&check, true);
  CHECK(!check.isChecked());
  QPushButton plain;
  plain.setObjectName("Plain");
  w.saveChecked(&plain);   // not checkable: warned about
  CHECK(kit::logHas("not checkable"));

  // the remembered answers of the question boxes
  using QB = MOBase::QuestionBoxMemory;
  CHECK(w.questionButton("win", "") == QDialogButtonBox::NoButton);
  CHECK(w.questionButton("win", "file.txt") == QDialogButtonBox::NoButton);
  w.setQuestionWindowButton("win", QDialogButtonBox::Yes);
  CHECK(w.questionButton("win", "") == QDialogButtonBox::Yes);
  CHECK(w.questionButton("win", "file.txt") == QDialogButtonBox::Yes);   // the window's answer
  w.setQuestionFileButton("win", "file.txt", QDialogButtonBox::No);
  CHECK(w.questionButton("win", "file.txt") == QDialogButtonBox::No);
  CHECK(w.questionButton("win", "other.txt") == QDialogButtonBox::Yes);
  CHECK(w.questionButton("win", "") == QDialogButtonBox::Yes);
  w.setQuestionFileButton("win", "file.txt", QDialogButtonBox::NoButton);
  CHECK(w.questionButton("win", "file.txt") == QDialogButtonBox::Yes);
  w.setQuestionWindowButton("win", QDialogButtonBox::NoButton);
  CHECK(w.questionButton("win", "") == QDialogButtonBox::NoButton);
  w.setQuestionWindowButton("win", QDialogButtonBox::Yes);
  w.resetQuestionButtons();
  CHECK(w.questionButton("win", "") == QDialogButtonBox::NoButton);
}

void colors()
{
  Settings s(ini("colors"), false);
  auto& c = s.colors();
  CHECK(c.modlistOverwrittenLoose() == QColor(0, 255, 0, 64));
  c.setModlistOverwrittenLoose(QColor(1, 2, 3, 4));
  CHECK(c.modlistOverwrittenLoose() == QColor(1, 2, 3, 4));
  CHECK(c.modlistOverwritingLoose() == QColor(255, 0, 0, 64));
  c.setModlistOverwritingLoose(QColor(5, 6, 7, 8));
  CHECK(c.modlistOverwritingLoose() == QColor(5, 6, 7, 8));
  CHECK(c.modlistOverwrittenArchive() == QColor(0, 255, 255, 64));
  c.setModlistOverwrittenArchive(QColor(9, 9, 9, 9));
  CHECK(c.modlistOverwrittenArchive() == QColor(9, 9, 9, 9));
  CHECK(c.modlistOverwritingArchive() == QColor(255, 0, 255, 64));
  c.setModlistOverwritingArchive(QColor(8, 8, 8, 8));
  CHECK(c.modlistOverwritingArchive() == QColor(8, 8, 8, 8));
  CHECK(c.modlistContainsPlugin() == QColor(0, 0, 255, 64));
  c.setModlistContainsPlugin(QColor(7, 7, 7, 7));
  CHECK(c.modlistContainsPlugin() == QColor(7, 7, 7, 7));
  CHECK(c.pluginListContained() == QColor(0, 0, 255, 64));
  c.setPluginListContained(QColor(6, 6, 6, 6));
  CHECK(c.pluginListContained() == QColor(6, 6, 6, 6));

  CHECK(!c.previousSeparatorColor());
  c.setPreviousSeparatorColor(QColor());   // an invalid color is no color
  CHECK(!c.previousSeparatorColor());
  c.setPreviousSeparatorColor(QColor(10, 20, 30));
  CHECK(c.previousSeparatorColor() == QColor(10, 20, 30));
  c.removePreviousSeparatorColor();
  CHECK(!c.previousSeparatorColor());

  using N = ColorSettings::NewSeparatorColor;
  CHECK(c.newSeparatorColor() == N::Random);
  c.setNewSeparatorColor(N::Previous);
  CHECK(c.newSeparatorColor() == N::Previous);
  c.setNewSeparatorColor(N::None);
  CHECK(c.newSeparatorColor() == N::None);
  s.setInstanceValue("Settings/newSeparatorColor", 17);   // not a mode: random
  CHECK(c.newSeparatorColor() == N::Random);
  s.setInstanceValue("Settings/newSeparatorColor", -2);
  CHECK(c.newSeparatorColor() == N::Random);

  CHECK(!c.colorSeparatorScrollbar());
  c.setColorSeparatorScrollbar(true);
  CHECK(c.colorSeparatorScrollbar());

  CHECK(ColorSettings::idealTextColor(QColor(255, 255, 255)) == QColor(Qt::black));
  CHECK(ColorSettings::idealTextColor(QColor(0, 0, 0)) == QColor(Qt::white));
  CHECK(ColorSettings::idealTextColor(QColor(0, 0, 0, 10)) == QColor(Qt::black));
  CHECK(ColorSettings::idealTextColor(QColor(127, 127, 127)) == QColor(Qt::white));
}

// ---- plugins

void plugins()
{
  const QString path = ini("plugins");
  // settings an earlier version stored
  {
    QSettings raw(path, QSettings::IniFormat);
    raw.setValue("Plugins/Alpha/enabled", true);
    raw.setValue("Plugins/Alpha/count", "12");
    raw.setValue("Plugins/Alpha/broken", "not a number");
    raw.setValue("Plugins/Beta/enabled", "maybe");
    raw.setValue("pluginBlacklist/size", 2);
    raw.setValue("pluginBlacklist/1/name", "old.dll");
    raw.setValue("pluginBlacklist/2/name", "older.dll");
    raw.sync();
  }
  Settings s(path, false);
  auto& p = s.plugins();
  QSignalSpy changes(&p, &PluginSettings::pluginSettingChanged);

  // registering reads the stored values (converted), the defaults for what isn't there or
  // can't be read, and moves "enabled" to the persistent ones
  Plug alpha("Alpha", {PluginSetting("enabled", "on?", false), PluginSetting("count", "how many", 3),
                       PluginSetting("broken", "number", 5), PluginSetting("fresh", "new", "text")});
  Plug beta("Beta", {PluginSetting("enabled", "on?", true)});
  p.clearPlugins();
  CHECK(p.blacklisted("old.dll"));   // clearPlugins reads the blacklist
  CHECK(p.plugins().empty());
  p.registerPlugin(&alpha);
  p.registerPlugin(&beta);
  CHECK(p.plugins() == std::vector<IPlugin*>({&alpha, &beta}));
  CHECK(p.setting("Alpha", "count") == 12);
  CHECK(p.setting("Alpha", "count").typeId() == QMetaType::Int);
  CHECK(kit::logHas("failed to interpret"));
  CHECK(p.setting("Alpha", "broken") == 5);
  CHECK(p.setting("Alpha", "fresh") == "text");
  CHECK(!p.setting("Alpha", "enabled").isValid());   // moved
  CHECK(!p.setting("Alpha", "missing").isValid());
  CHECK(!p.setting("Nobody", "x").isValid());
  CHECK(p.persistent("Alpha", "enabled", false) == true);
  CHECK(p.descriptions("Alpha")["count"].toString() == "how many (default: 3)");
  CHECK(!p.descriptions("Alpha").contains("enabled"));
  // any text counts as a bool; a plugin that never stored one keeps none
  CHECK(p.persistent("Beta", "enabled", QVariant()) == true);
  Plug gamma("Gamma", {PluginSetting("enabled", "on?", true)});
  p.registerPlugin(&gamma);
  CHECK(!p.persistent("Gamma", "enabled", QVariant()).isValid());
  p.unregisterPlugin(&gamma);
  s.sync();
  CHECK(!QSettings(path, QSettings::IniFormat).contains("Plugins/Alpha/enabled"));

  // persistent values
  CHECK(p.persistent("Nobody", "k", 4) == 4);
  p.setPersistent("Beta", "key", "value", false);
  CHECK(p.persistent("Beta", "key", QVariant()) == "value");
  p.setPersistent("Beta", "synced", 1, true);
  CHECK(p.persistent("Beta", "synced", QVariant()) == 1);
  bool threw = false;
  try {
    p.setPersistent("Nobody", "k", 1, false);
  } catch (const MOBase::MyException&) {
    threw = true;
  }
  CHECK(threw);

  // changing a setting tells whoever listens
  changes.clear();
  p.setSetting("Alpha", "count", 20);
  CHECK(p.setting("Alpha", "count") == 20);
  CHECK(changes.count() == 1);
  CHECK(changes.at(0).at(0) == "Alpha" && changes.at(0).at(2) == 12 && changes.at(0).at(3) == 20);
  threw = false;
  try {
    p.setSetting("Nobody", "k", 1);
  } catch (const MOBase::MyException&) {
    threw = true;
  }
  CHECK(threw);

  // all of a plugin's settings at once: what changed, was added and was removed
  changes.clear();
  p.setSettings("Alpha", QVariantMap{{"count", 20}, {"fresh", "other"}, {"extra", 1}});
  CHECK(changes.count() == 3);   // fresh changed, extra added, broken removed (count didn't change)
  CHECK(p.settings("Alpha").value("fresh") == "other");
  CHECK(!p.settings("Alpha").contains("broken"));
  threw = false;
  try {
    p.setSettings("Nobody", {});
  } catch (const MOBase::MyException&) {
    threw = true;
  }
  CHECK(threw);

  p.save();
  CHECK(readIni(s, path).contains("Alpha\\fresh=other") || readIni(s, path).contains("Alpha/fresh=other"));

  // the blacklist: added, replaced, and shrunk on disk
  p.addBlacklist("new.dll");
  CHECK(p.blacklisted("new.dll"));
  CHECK(p.blacklisted("NEW.DLL"));
  CHECK(!p.blacklisted("new_csharp.dll"));
  CHECK(p.blacklist().size() == 3);
  p.setBlacklist({"only.dll"});
  CHECK(p.blacklist() == QSet<QString>({"only.dll"}));
  CHECK(!p.blacklisted("new.dll"));
  p.save();
  CHECK(readIni(s, path).contains("only.dll"));
  CHECK(!readIni(s, path).contains("older.dll"));
  p.setBlacklist({"only.dll", "second.dll"});
  p.save();
  CHECK(readIni(s, path).contains("second.dll"));

  // unregistering
  p.unregisterPlugin(&alpha);
  CHECK(p.plugins() == std::vector<IPlugin*>({&beta}));
  CHECK(!p.setting("Alpha", "count").isValid());
  Plug stranger("Stranger");
  p.unregisterPlugin(&stranger);   // never registered: nothing happens
  CHECK(p.plugins().size() == 1);
}

// ---- paths

void paths()
{
  const QString path = ini("paths");
  Settings s(path, false);
  auto& p = s.paths();
  const QString dataDir = QFileInfo(path).dir().path();

  CHECK(PathSettings::resolve("%BASE_DIR%/mods", "C:/base") == "C:/base/mods");
  CHECK(PathSettings::makeDefaultPath("mods") == "%BASE_DIR%/mods");
  CHECK(p.base() == dataDir);
  p.setBase("D:\\MO2\\instance");
  CHECK(p.base() == "D:/MO2/instance");
  p.setBase("");
  CHECK(p.base() == dataDir);
  p.setBase("D:/Base");

  CHECK(p.downloads() == "D:/Base/downloads");
  CHECK(p.downloads(false) == "%BASE_DIR%/downloads");
  CHECK(p.mods() == "D:/Base/mods");
  CHECK(p.cache() == "D:/Base/webcache");
  CHECK(p.profiles() == "D:/Base/profiles");
  CHECK(p.overwrite() == "D:/Base/overwrite");

  p.setDownloads("E:\\Downloads");
  CHECK(p.downloads() == "E:/Downloads");
  p.setMods("E:/Mods");
  CHECK(p.mods() == "E:/Mods");
  p.setCache("E:/Cache");
  CHECK(p.cache() == "E:/Cache");
  p.setProfiles("%BASE_DIR%/perfiles");
  CHECK(p.profiles() == "D:/Base/perfiles");
  CHECK(p.profiles(false) == "%BASE_DIR%/perfiles");
  p.setOverwrite("E:/Over");
  CHECK(p.overwrite() == "E:/Over");
  p.setDownloads("");   // back to the default
  CHECK(p.downloads() == "D:/Base/downloads");

  // the recent folders
  CHECK(p.recent().empty());
  p.setRecent({{"game", "C:/Games"}, {"mods", "D:/Mods"}});
  CHECK(p.recent().size() == 2);
  CHECK(p.recent().at("game") == "C:/Games");
  p.setRecent({{"game", "C:/Games/Other"}});   // fewer: the section is cleared first
  CHECK(p.recent().size() == 1);
  CHECK(p.recent().at("game") == "C:/Games/Other");
  p.setRecent({{"a", "1"}, {"b", "2"}, {"c", "3"}});
  CHECK(p.recent().size() == 3);
  // an entry without a name or a folder is skipped
  QSettings raw(path, QSettings::IniFormat);
  raw.setValue("recentDirectories/4/name", "lonely");
  raw.setValue("recentDirectories/size", 4);
  raw.sync();
  CHECK(p.recent().size() == 3);
}

// ---- network

void network()
{
  const QString path = ini("network");
  Settings s(path, false);
  auto& n = s.network();

  CHECK(!n.offlineMode());
  n.setOfflineMode(true);
  CHECK(n.offlineMode());
  CHECK(!n.useProxy());
  n.setUseProxy(true);
  CHECK(n.useProxy());

  CHECK(!n.useCustomBrowser());
  CHECK(n.customBrowserCommand().isEmpty());
  n.setCustomBrowserCommand("firefox.exe \"%1\"");
  CHECK(n.customBrowserCommand() == "firefox.exe \"%1\"");
  n.setUseCustomBrowser(true);
  CHECK(n.useCustomBrowser());
  n.setUseCustomBrowser(false);
  CHECK(!n.useCustomBrowser());

  // servers
  CHECK(n.servers().empty());
  const QDate today = QDate::currentDate();
  ServerList list;
  list.add(ServerInfo("Paris", true, today, 1, {100, 200, 0}));
  list.add(ServerInfo("Prague", false, today, 0, {}));
  list.add(ServerInfo("Ancient", false, today.addYears(-3), 0, {}));
  n.updateServers(list);
  auto stored = n.servers();
  CHECK(stored.size() == 2);   // the one not seen for long is dropped
  bool paris = false;
  for (const auto& server : stored) {
    if (server.name() == "Paris") {
      paris = true;
      CHECK(server.isPremium());
      CHECK(server.preferred() == 1);
      CHECK(server.lastDownloads() == ServerInfo::SpeedList({100, 200}));
    }
  }
  CHECK(paris);

  // fewer servers: the section is cleared first
  ServerList one;
  one.add(ServerInfo("Paris", true, today, 1, {300}));
  n.updateServers(one);
  CHECK(n.servers().size() == 1);

  n.setDownloadSpeed("Paris", 500);
  CHECK(n.servers().begin()->lastDownloads().size() == 2);
  n.setDownloadSpeed("Nowhere", 500);
  CHECK(kit::logHas("server 'Nowhere' not found"));
  n.dump();
  CHECK(kit::logHas("Paris premium=yes", false));
  ServerList noPremium;
  noPremium.add(ServerInfo("Rome", false, today, 0, {}));
  n.updateServers(noPremium);
  n.dump();
  CHECK(kit::logHas("Rome premium=no"));
}

// ---- Nexus

void nexus()
{
  const QString path = ini("nexus");
  Settings s(path, false);
  auto& n = s.nexus();

  CHECK(n.endorsementIntegration());
  n.setEndorsementIntegration(false);
  CHECK(!n.endorsementIntegration());
  CHECK(n.endorsementState() == EndorsementState::NoDecision);
  n.setEndorsementState(EndorsementState::Accepted);
  CHECK(n.endorsementState() == EndorsementState::Accepted);
  n.setEndorsementState(EndorsementState::Refused);
  CHECK(n.endorsementState() == EndorsementState::Refused);
  n.setEndorsementState(EndorsementState::NoDecision);
  CHECK(n.endorsementState() == EndorsementState::NoDecision);
  CHECK(!readIni(s, path).contains("revamped_endorse_state"));
  CHECK(endorsementStateFromString("Endorsed") == EndorsementState::Accepted);
  CHECK(endorsementStateFromString("Abstained") == EndorsementState::Refused);
  CHECK(endorsementStateFromString("whatever") == EndorsementState::NoDecision);
  CHECK(toString(EndorsementState::Accepted) == "Endorsed");
  CHECK(toString(EndorsementState::Refused) == "Abstained");
  CHECK(toString(EndorsementState::NoDecision).isEmpty());

  CHECK(n.trackedIntegration());
  n.setTrackedIntegration(false);
  CHECK(!n.trackedIntegration());
  CHECK(n.categoryMappings());
  n.setCategoryMappings(false);
  CHECK(!n.categoryMappings());

  // the numbers of seconds the validation waits
  CHECK(n.validationTimeouts() == std::vector<std::chrono::seconds>({std::chrono::seconds(10),
                                                                    std::chrono::seconds(15),
                                                                    std::chrono::seconds(20)}));
  s.setInstanceValue("Settings/validation_timeouts", "5 7  30");
  CHECK(n.validationTimeouts() == std::vector<std::chrono::seconds>({std::chrono::seconds(5),
                                                                    std::chrono::seconds(7),
                                                                    std::chrono::seconds(30)}));
  s.setInstanceValue("Settings/validation_timeouts", "x 101 -3 4");
  CHECK(n.validationTimeouts() == std::vector<std::chrono::seconds>({std::chrono::seconds(4)}));
  CHECK(kit::logHas("bad validation_timeouts number 'x'"));
  s.setInstanceValue("Settings/validation_timeouts", "bad");
  CHECK(n.validationTimeouts().size() == 3);

  // registering as the handler of nxm links runs the helper with the names of the game
  Game game;
  game.m_valid = {"SkyrimSE", "skyrimspecialedition", "Skyrim VR", " "};
  s.managedGameChanged(&game);
  auto previous = shellseam::setShellExecute(&fakeShellExecute);
  g_shellCalls = 0;
  CHECK(n.registerAsNXMHandler(false, nullptr));
  CHECK(g_shellCalls == 1);
  CHECK(g_shellFile.endsWith(QString::fromStdWString(AppConfig::nxmHandlerExe())));
  CHECK(g_shellParameters.startsWith("reg skyrimse,skyrimspecialedition,Skyrim VR "));
  CHECK(g_shellParameters.contains("\""));
  CHECK(n.registerAsNXMHandler(true, nullptr));
  CHECK(g_shellParameters.startsWith("forcereg "));

  // the helper can't start: the user is told
  {
    kit::DialogCloser closer;
    g_shellWorks = false;
    CHECK(!n.registerAsNXMHandler(false, nullptr));
    CHECK(closer.closed == 1);
    CHECK(closer.texts.at(0).contains("Failed to start the helper application"));
    g_shellWorks = true;
  }
  shellseam::setShellExecute(previous);
  s.managedGameChanged(nullptr);

  // what the dump says of the helper's own ini
  const QString root = g_scratch + "/instances";
  g_instanceRoot     = root;
  const QString nxmIni = root + "/" + QString::fromStdWString(AppConfig::nxmHandlerIni());
  n.dump();
  CHECK(kit::logHas("nxm ini not found"));
  QDir().mkpath(root);
  kit::write(nxmIni, "[General]\nnoregister=true\n\n[handlers]\nsize=1\n1\\games=skyrim\n"
                     "1\\executable=C:/x.exe\n1\\arguments=\"%1\"\n");
  n.dump();
  CHECK(kit::logHas("nxmhandler settings:", false));
  CHECK(kit::logHas(" . noregister: true", false));
  CHECK(kit::logHas("games:      skyrim", false));
  CHECK(kit::logHas("executable: C:/x.exe", true));
  kit::write(nxmIni, "[handlers]\nsize=0\n");
  n.dump();
  CHECK(kit::logHas("noregister: (not found)"));
  QFile::remove(nxmIni);
  QDir().mkpath(nxmIni);   // a folder where the file should be
  n.dump();
  CHECK(kit::logHas("can't read nxm ini"));
  QDir(nxmIni).removeRecursively();
}

// ---- Steam

void steam()
{
  Settings s(ini("steam"), false);
  auto& st = s.steam();
  Game game;
  s.managedGameChanged(&game);

  CHECK(st.appID() == "489830");
  st.setAppID("1234");
  CHECK(st.appID() == "1234");
  st.setAppID("");
  CHECK(st.appID() == "489830");

  QString user, pass;
  CHECK(!st.login(user, pass));
  CHECK(user.isEmpty() && pass.isEmpty());
  st.setLogin("someone", "secret");
  CHECK(st.login(user, pass));
  CHECK(user == "someone" && pass == "secret");
  st.setLogin("someone", "");   // a name without a password isn't a login
  CHECK(!st.login(user, pass));
  CHECK(user == "someone");
  st.setLogin("someone", "secret");
  st.setLogin("", "ignored");   // no name: both go
  CHECK(!st.login(user, pass));
  CHECK(user.isEmpty() && pass.isEmpty());

  // a credential Windows refuses (the name is too long): logged
  setCredentialPrefix(QString(40000, QChar('p')));
  kit::logHas("", true);
  st.setLogin("someone", "secret");
  CHECK(kit::logHas("Storing or deleting password failed"));
  st.setLogin("", "");
  setCredentialPrefix(QString("mo2r-settings-test-%1_").arg(::GetCurrentProcessId()));
  st.setLogin("", "");
  s.managedGameChanged(nullptr);
}

// ---- the interface

void interfaceSettings()
{
  Settings s(ini("interface"), false);
  auto& i = s.interface();

  CHECK(i.lockGUI());
  i.setLockGUI(false);
  CHECK(!i.lockGUI());

  // animations: the older on/off value wins when it is off
  CHECK(i.animationsEnabled());
  CHECK(i.animationLevel() == "standard");
  i.setAnimationLevel("reduced");
  CHECK(i.animationLevel() == "reduced");
  CHECK(i.animationsEnabled());
  i.setAnimationLevel("OFF");
  CHECK(i.animationLevel() == "off");
  CHECK(!i.animationsEnabled());
  i.setAnimationsEnabled(false);
  CHECK(i.animationLevel() == "off");
  i.setAnimationsEnabled(true);

  CHECK(!i.styleName());
  i.setStyleName("dark.qss");
  CHECK(i.styleName() == "dark.qss");
  CHECK(!i.oledBackground());
  i.setOledBackground(true);
  CHECK(i.oledBackground());
  CHECK(!i.themeChoicePromptCompleted());
  i.setThemeChoicePromptCompleted(true);
  CHECK(i.themeChoicePromptCompleted());

  CHECK(i.collapsibleSeparators(Qt::AscendingOrder));
  CHECK(i.collapsibleSeparators(Qt::DescendingOrder));
  i.setCollapsibleSeparators(false, true);
  CHECK(!i.collapsibleSeparators(Qt::AscendingOrder));
  CHECK(i.collapsibleSeparators(Qt::DescendingOrder));
  CHECK(i.collapsibleSeparatorsHighlightTo());
  i.setCollapsibleSeparatorsHighlightTo(false);
  CHECK(!i.collapsibleSeparatorsHighlightTo());
  CHECK(i.collapsibleSeparatorsHighlightFrom());
  i.setCollapsibleSeparatorsHighlightFrom(false);
  CHECK(!i.collapsibleSeparatorsHighlightFrom());
  CHECK(i.collapsibleSeparatorsIcons(3));
  i.setCollapsibleSeparatorsIcons(3, false);
  CHECK(!i.collapsibleSeparatorsIcons(3));
  CHECK(i.collapsibleSeparatorsIcons(4));
  CHECK(!i.collapsibleSeparatorsPerProfile());
  i.setCollapsibleSeparatorsPerProfile(true);
  CHECK(i.collapsibleSeparatorsPerProfile());
  CHECK(!i.saveFilters());
  i.setSaveFilters(true);
  CHECK(i.saveFilters());
  CHECK(!i.autoCollapseOnHover());
  i.setAutoCollapseOnHover(true);
  CHECK(i.autoCollapseOnHover());
  CHECK(i.checkUpdateAfterInstallation());
  i.setCheckUpdateAfterInstallation(false);
  CHECK(!i.checkUpdateAfterInstallation());
  CHECK(!i.compactDownloads());
  i.setCompactDownloads(true);
  CHECK(i.compactDownloads());
  CHECK(!i.metaDownloads());
  i.setMetaDownloads(true);
  CHECK(i.metaDownloads());
  CHECK(!i.hideDownloadsAfterInstallation());
  i.setHideDownloadsAfterInstallation(true);
  CHECK(i.hideDownloadsAfterInstallation());
  CHECK(!i.hideAPICounter());
  i.setHideAPICounter(true);
  CHECK(i.hideAPICounter());
  CHECK(i.displayForeign());
  i.setDisplayForeign(false);
  CHECK(!i.displayForeign());
  CHECK(i.showChangeGameConfirmation());
  i.setShowChangeGameConfirmation(false);
  CHECK(!i.showChangeGameConfirmation());
  CHECK(i.doubleClicksOpenPreviews());
  i.setDoubleClicksOpenPreviews(false);
  CHECK(!i.doubleClicksOpenPreviews());

  FilterWidget::Options o;
  CHECK(!i.filterOptions().useRegex);
  o.useRegex           = true;
  o.regexCaseSensitive = true;
  o.regexExtended      = true;
  o.scrollToSelection  = true;
  i.setFilterOptions(o);
  const auto back = i.filterOptions();
  CHECK(back.useRegex && back.regexCaseSensitive && back.regexExtended && back.scrollToSelection);

  // the language: the instance's own, else the one of the instance dialogs, else Windows'
  GlobalSettings::setLanguage("");
  GlobalSettings::setUiLanguages({"en-US"});
  CHECK(i.language() == "en_US");
  i.setLanguage("pt-BR");   // an older version wrote a BCP 47 tag
  CHECK(i.language() == "pt_BR");
  i.setLanguage("");
  GlobalSettings::setLanguage("fr_FR");
  CHECK(i.language() == "fr_FR");
  GlobalSettings::setLanguage("");
}

void diagnostics()
{
  Settings s(ini("diagnostics"), false);
  auto& d = s.diagnostics();
  CHECK(d.logLevel() == log::Levels::Info);
  d.setLogLevel(log::Levels::Error);
  CHECK(d.logLevel() == log::Levels::Error);
  CHECK(d.lootLogLevel() == lootcli::LogLevels::Info);
  d.setLootLogLevel(lootcli::LogLevels::Trace);
  CHECK(d.lootLogLevel() == lootcli::LogLevels::Trace);
  CHECK(d.coreDumpType() == env::CoreDumpTypes::Mini);
  d.setCoreDumpType(env::CoreDumpTypes::Full);
  CHECK(d.coreDumpType() == env::CoreDumpTypes::Full);
  CHECK(d.maxCoreDumps() == 5);
  d.setMaxCoreDumps(9);
  CHECK(d.maxCoreDumps() == 9);
  CHECK(d.spawnDelay() == std::chrono::seconds(0));
  s.setInstanceValue("Settings/spawn_delay", 4);
  CHECK(d.spawnDelay() == std::chrono::seconds(4));
}

// ---- the instance-wide settings

void globalSettings()
{
  const QString app = g_scratch + "/app";
  QDir().mkpath(app);
  GlobalSettings::setApplicationDirectory(app);

  // where the file is: beside the program when it is portable, else under the data folder
  // (here the one of Qt's test mode)
  const QString shared = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                             .filePath("MO2 Revamped");
  CHECK(QDir::fromNativeSeparators(GlobalSettings::directory()) == QDir::fromNativeSeparators(shared));
  for (const char* marker : {"portable.txt", "ModOrganizer.ini", "MO2-Revamped-Global.ini"}) {
    const QString dir = g_scratch + "/portable-" + marker;
    QDir().mkpath(dir);
    kit::write(dir + "/" + marker);
    GlobalSettings::setApplicationDirectory(dir);
    CHECK(QDir::fromNativeSeparators(GlobalSettings::directory()) == QDir::fromNativeSeparators(dir));
  }
  const QString only = g_scratch + "/elden-only";
  QDir().mkpath(only);
  kit::write(only + "/eldenring-only.portable");
  GlobalSettings::setApplicationDirectory(only);
  GlobalSettings::setValue("probe", 1);
  CHECK(QFileInfo::exists(only + "/EldenRingOnly.ini"));
  GlobalSettings::setApplicationDirectory(app);
  QDir().mkpath(app);
  kit::write(app + "/portable.txt");   // from here on the folder is portable

  // current instance
  CHECK(GlobalSettings::currentInstance().isEmpty());
  GlobalSettings::setCurrentInstance("Skyrim");
  CHECK(GlobalSettings::currentInstance() == "Skyrim");
  CHECK(!GlobalSettings::currentInstanceForInstallation("install-1"));
  GlobalSettings::setCurrentInstanceForInstallation("Fallout", "install-1");
  CHECK(GlobalSettings::currentInstanceForInstallation("install-1") == "Fallout");
  CHECK(!GlobalSettings::currentInstanceForInstallation("install-2"));

  CHECK(!GlobalSettings::value("nothing").isValid());
  CHECK(GlobalSettings::value("nothing", 3) == 3);
  GlobalSettings::setValue("something", "x");
  CHECK(GlobalSettings::value("something") == "x");
  GlobalSettings::remove("something");
  CHECK(!GlobalSettings::value("something").isValid());

  // the scale of the interface
  CHECK(GlobalSettings::interfaceScales() == QList<int>({80, 90, 100, 110, 125}));
  CHECK(GlobalSettings::normalizedInterfaceScale(110) == 110);
  CHECK(GlobalSettings::normalizedInterfaceScale(115) == 100);
  CHECK(GlobalSettings::interfaceScale() == 100);
  GlobalSettings::setInterfaceScale(125);
  CHECK(GlobalSettings::interfaceScale() == 125);
  GlobalSettings::setInterfaceScale(77);
  CHECK(GlobalSettings::interfaceScale() == 100);
  GlobalSettings::setInterfaceScale(90);
  CHECK(GlobalSettings::interfaceScaleBeforeApplication() == 90);
  // no file there: 100
  QDir().mkpath(g_scratch + "/nothing-here");
  kit::write(g_scratch + "/nothing-here/portable.txt");
  GlobalSettings::setApplicationDirectory(g_scratch + "/nothing-here");
  CHECK(GlobalSettings::interfaceScaleBeforeApplication() == 100);
  // with no folder given, the program's own: the test's folder has no global file
  GlobalSettings::setApplicationDirectory("");
  CHECK(GlobalSettings::interfaceScaleBeforeApplication() >= 80);
  GlobalSettings::setApplicationDirectory(app);

  CHECK(!GlobalSettings::greyscaleText());
  GlobalSettings::setGreyscaleText(true);
  CHECK(GlobalSettings::greyscaleText());
  CHECK(!GlobalSettings::noticeSoundOnly());
  GlobalSettings::setNoticeSoundOnly(true);
  CHECK(GlobalSettings::noticeSoundOnly());

  // developer and tester mode are removed when off
  CHECK(!GlobalSettings::developerMode());
  GlobalSettings::setDeveloperMode(true);
  CHECK(GlobalSettings::developerMode());
  CHECK(readIni(app + "/MO2-Revamped-Global.ini").contains("developer_mode"));
  GlobalSettings::setDeveloperMode(false);
  CHECK(!GlobalSettings::developerMode());
  CHECK(!readIni(app + "/MO2-Revamped-Global.ini").contains("developer_mode"));
  CHECK(!GlobalSettings::testerMode());
  GlobalSettings::setTesterMode(true);
  CHECK(GlobalSettings::testerMode());
  GlobalSettings::setTesterMode(false);
  CHECK(!GlobalSettings::testerMode());
  CHECK(!readIni(app + "/MO2-Revamped-Global.ini").contains("tester_mode"));

  // values per instance: the portable one has no identifier
  CHECK(GlobalSettings::instanceValue("Notes", "Skyrim SE").isEmpty());
  GlobalSettings::setInstanceValue("Notes", "Skyrim SE", "  my notes ");
  CHECK(GlobalSettings::instanceValue("Notes", "Skyrim SE") == "my notes");
  GlobalSettings::setInstanceValue("Notes", "", "portable notes");
  CHECK(GlobalSettings::instanceValue("Notes", "") == "portable notes");
  CHECK(readIni(app + "/MO2-Revamped-Global.ini").contains("portable-root"));
  GlobalSettings::setInstanceValue("Notes", "Skyrim SE", "   ");   // blank removes it
  CHECK(GlobalSettings::instanceValue("Notes", "Skyrim SE").isEmpty());

  CHECK(!GlobalSettings::hideCreateInstanceIntro());
  GlobalSettings::setHideCreateInstanceIntro(true);
  CHECK(GlobalSettings::hideCreateInstanceIntro());
  CHECK(!GlobalSettings::hideCategoryReminder());
  GlobalSettings::setHideCategoryReminder(true);
  CHECK(GlobalSettings::hideCategoryReminder());
  CHECK(!GlobalSettings::hideAssignCategoriesQuestion());
  GlobalSettings::setHideAssignCategoriesQuestion(true);
  CHECK(GlobalSettings::hideAssignCategoriesQuestion());
  GlobalSettings::resetDialogs();
  CHECK(!GlobalSettings::hideCreateInstanceIntro());
  CHECK(!GlobalSettings::hideCategoryReminder());
  CHECK(!GlobalSettings::hideAssignCategoriesQuestion());

  // the language: chosen, else the one the installer left, else none
  CHECK(GlobalSettings::language().isEmpty());
  kit::write(app + "/setup-language.txt", "not a language");
  CHECK(GlobalSettings::language().isEmpty());
  kit::write(app + "/setup-language.txt", "pt_BR\r\n");
  CHECK(GlobalSettings::language() == "pt_BR");
  QFile::remove(app + "/setup-language.txt");
  CHECK(GlobalSettings::language() == "pt_BR");   // kept in the file now
  GlobalSettings::setLanguage("de");
  CHECK(GlobalSettings::language() == "de");
  GlobalSettings::setLanguage("");

  // the Windows language, when there is a translation for it
  const QString translations = app + "/translations";
  const QString prefix = QString::fromStdWString(AppConfig::translationPrefix()) + "_";
  QDir().mkpath(translations);
  GlobalSettings::setUiLanguages({"en-US", "es-ES"});
  CHECK(GlobalSettings::systemLanguage() == "en_US");   // English needs none, and stops there
  GlobalSettings::setUiLanguages({"es-ES", "fr-FR"});
  CHECK(GlobalSettings::systemLanguage() == "en_US");   // no file for either
  kit::write(translations + "/" + prefix + "fr_FR.qm");
  CHECK(GlobalSettings::systemLanguage() == "fr_FR");   // the second tag
  kit::write(translations + "/" + prefix + "es_MX.qm");
  CHECK(GlobalSettings::systemLanguage() == "es_MX");   // another territory of the first
  kit::write(translations + "/" + prefix + "es.qm");
  CHECK(GlobalSettings::systemLanguage() == "es");      // the language alone
  kit::write(translations + "/" + prefix + "es_ES.qm");
  CHECK(GlobalSettings::systemLanguage() == "es_ES");   // the full tag
  // languages with only Revamped's file
  kit::write(translations + "/revamped_cs.qm");
  GlobalSettings::setUiLanguages({"cs-CZ"});
  CHECK(GlobalSettings::systemLanguage() == "cs");
  kit::write(translations + "/revamped_nl_NL.qm");
  GlobalSettings::setUiLanguages({"nl-BE"});
  CHECK(GlobalSettings::systemLanguage() == "nl_NL");
  // Hong Kong reads the traditional characters, not the first Chinese file there is
  kit::write(translations + "/" + prefix + "zh_CN.qm");
  kit::write(translations + "/" + prefix + "zh_TW.qm");
  GlobalSettings::setUiLanguages({"zh-Hant-HK"});
  CHECK(GlobalSettings::systemLanguage() == "zh_TW");
  GlobalSettings::setUiLanguages({"zh-Hans-SG"});
  CHECK(GlobalSettings::systemLanguage() == "zh_CN");
  GlobalSettings::setUiLanguages({});

  // the Nexus API key and sign-in live in the Windows Credential Manager
  QString key;
  CHECK(!GlobalSettings::nexusApiKey(key));
  CHECK(!GlobalSettings::hasNexusApiKey());
  CHECK(!GlobalSettings::hasNexusCredentials());
  CHECK(GlobalSettings::setNexusApiKey("api-key-value"));
  CHECK(GlobalSettings::nexusApiKey(key));
  CHECK(key == "api-key-value");
  CHECK(GlobalSettings::hasNexusApiKey());
  CHECK(GlobalSettings::hasNexusCredentials());
  CHECK(GlobalSettings::clearNexusApiKey());
  CHECK(!GlobalSettings::hasNexusApiKey());
  setCredentialPrefix(QString(40000, QChar('p')));
  kit::logHas("", true);
  CHECK(!GlobalSettings::setNexusApiKey("x"));
  CHECK(kit::logHas("Storing API key failed"));
  CHECK(!GlobalSettings::setNexusOAuthTokens("refresh", "access"));
  CHECK(kit::logHas("Storing the Nexus sign-in failed"));
  setCredentialPrefix(QString("mo2r-settings-test-%1_").arg(::GetCurrentProcessId()));

  QString refresh, access;
  CHECK(!GlobalSettings::nexusOAuthTokens(refresh, access));
  CHECK(!GlobalSettings::hasNexusOAuthSession());   // the build has no client id
  // a token longer than one credential holds goes in pieces
  const QString longAccess(3000, QChar('a'));
  CHECK(GlobalSettings::setNexusOAuthTokens("refresh-token", longAccess));
  CHECK(GlobalSettings::nexusOAuthTokens(refresh, access));
  CHECK(refresh == "refresh-token");
  CHECK(access == longAccess);
  CHECK(!GlobalSettings::hasNexusOAuthSession());
  CHECK(GlobalSettings::setNexusOAuthTokens("refresh-token", "short"));   // the pieces left go
  CHECK(GlobalSettings::nexusOAuthTokens(refresh, access));
  CHECK(access == "short");
  // too long to store at all: 8 pieces hold 8 x 1000 characters
  CHECK(!GlobalSettings::setNexusOAuthTokens("refresh-token", QString(20000, QChar('z'))));
  CHECK(kit::logHas("too long to store"));
  CHECK(GlobalSettings::clearNexusOAuthTokens());
  CHECK(!GlobalSettings::nexusOAuthTokens(refresh, access));
}

// the question boxes ask the settings of the running instance through callbacks
void globalInstance(const QString& path)
{
  {
    Settings s(path, true);
    CHECK(Settings::maybeInstance() == &s);
    CHECK(&Settings::instance() == &s);

    using QB = MOBase::QuestionBoxMemory;
    QB::setWindowMemory("asked", QDialogButtonBox::Yes);
    CHECK(QB::getMemory("asked", "") == QDialogButtonBox::Yes);
    QB::setFileMemory("asked", "a.txt", QDialogButtonBox::No);
    CHECK(QB::getMemory("asked", "a.txt") == QDialogButtonBox::No);
    CHECK(s.widgets().questionButton("asked", "a.txt") == QDialogButtonBox::No);
    // asking a remembered question shows nothing
    CHECK(QB::query(nullptr, "asked", "title", "text", QDialogButtonBox::Yes | QDialogButtonBox::No) ==
          QDialogButtonBox::Yes);

    // a custom browser is set when the instance starts: the next one reads it
    s.network().setCustomBrowserCommand("browser.exe \"%1\"");
    s.network().setUseCustomBrowser(true);

    // a second one is refused
    bool threw = false;
    try {
      Settings second(ini("second"), true);
    } catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    // the failed one's callbacks went to the question boxes: the running ones come back
    QB::setCallbacks({}, {}, {});
  }
  CHECK(Settings::maybeInstance() == nullptr);

  // an instance that was never the global one leaves the callbacks alone
  {
    Settings s(path, true);
    Settings other(ini("other"), false);
  }
  CHECK(Settings::maybeInstance() == nullptr);

  // starting with a custom browser already chosen
  {
    Settings s(path, true);
    CHECK(s.network().useCustomBrowser());
    s.network().setUseCustomBrowser(false);
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  g_scratch = kit::scratch("settings");
  // Qt's offscreen platform with two named monitors (the primary one is the first by
  // name): the last main window's is remembered by its name, and windows move between
  // them
  kit::write(g_scratch + "/screens/screen.json",
             R"({"screens":[{"name":"first","x":0,"y":0,"width":1920,"height":1080},
{"name":"second","x":1920,"y":0,"width":1280,"height":720}]})");
  QDir::setCurrent(g_scratch + "/screens");
  qputenv("QT_QPA_PLATFORM", "offscreen:configfile=screen.json");
  QApplication app(argc, argv);
  CHECK(QGuiApplication::primaryScreen()->name() == "first");
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("settings_test");
  setCredentialPrefix(QString("mo2r-settings-test-%1_").arg(::GetCurrentProcessId()));
  GlobalSettings::setApplicationDirectory(g_scratch + "/app");
  std::printf("-- %s\n", "startupAndUpdates");
  startupAndUpdates();
  std::printf("-- %s\n", "generalValues");
  generalValues();
  std::printf("-- %s\n", "executables");
  executables();
  std::printf("-- %s\n", "syncAndDump");
  syncAndDump();
  std::printf("-- %s\n", "gameSettings");
  gameSettings();
  std::printf("-- %s\n", "geometryBasics");
  geometryBasics();
  std::printf("-- %s\n", "toolbarsAndDocks");
  toolbarsAndDocks();
  std::printf("-- %s\n", "windowPlacement");
  windowPlacement();
  std::printf("-- %s\n", "monitors");
  monitors();
  std::printf("-- %s\n", "widgetSettings");
  widgetSettings();
  std::printf("-- %s\n", "colors");
  colors();
  std::printf("-- %s\n", "plugins");
  plugins();
  std::printf("-- %s\n", "paths");
  paths();
  std::printf("-- %s\n", "network");
  network();
  std::printf("-- %s\n", "nexus");
  nexus();
  std::printf("-- %s\n", "steam");
  steam();
  std::printf("-- %s\n", "interfaceSettings");
  interfaceSettings();
  std::printf("-- %s\n", "diagnostics");
  diagnostics();
  std::printf("-- %s\n", "globalSettings");
  globalSettings();
  std::printf("-- %s\n", "globalInstance");
  globalInstance(ini("global"));

  // the folder Qt's test mode gave the non-portable file
  QDir(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath("MO2 Revamped"))
      .removeRecursively();
  return kit::finish("settings_test");
}

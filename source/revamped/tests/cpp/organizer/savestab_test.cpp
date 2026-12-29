// MO2 Revamped: tests for savestab.cpp and activatemodsdialog.cpp (not shipped), the Saves tab:
// which folder it reads, what it lists, what deleting saves removes (and says when something
// stays), the right-click menu, restoring a save's plugins and watching the folder. Real files
// in the temp folder and a fake game, profile and core made here. savestab.cpp is part of this
// source: the Recycle Bin and Explorer are stand-ins.
// Build and run: coverage.ps1 -Only organizer -OnlyTests savestab_test
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "test_fakes.h"

#include "activatemodsdialog.h"
#include "eldenringsavesettings.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "menuutils.h"
#include "testerevents.h"

#include <iplugingame.h>
#include <isavegame.h>
#include <isavegameinfowidget.h>
#include <localsavegames.h>
#include <report.h>
#include <savegameinfo.h>
#include <tutorialmanager.h>
#include <utility.h>

#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QScreen>
#include <QFileSystemWatcher>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <deque>
#include <optional>
#include <typeindex>

using namespace MOBase;

void setExceptionHandlers() {}

namespace
{
QStringList g_calls;
}

#include "ui_mainwindow.h"   // fixtures/savestab: only the widgets the tab uses

// ---- the profile, the features and the core

#define PROFILE_H
class Profile
{
public:
  QString m_path;
  bool m_local = false;
  std::map<unsigned int, bool> enabled;

  QString absolutePath() const { return m_path; }
  bool localSavesEnabled() const { return m_local; }
  QString savePath() const { return m_path + "/saves"; }
  QString absoluteIniFilePath(const QString& ini) const
  {
    return m_path + "/" + QFileInfo(ini).fileName();
  }
  void setModEnabled(unsigned int index, bool on)
  {
    enabled[index] = on;
    g_calls << QString("mod %1 %2").arg(index).arg(on ? "on" : "off");
  }
  void writeModlist() { g_calls << "writeModlist"; }
};

#define GAMEFEATURES_H
class GameFeatures
{
public:
  std::map<std::type_index, std::shared_ptr<MOBase::GameFeature>> map;
  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    const auto iter = map.find(std::type_index(typeid(T)));
    return iter == map.end() ? nullptr : std::static_pointer_cast<T>(iter->second);
  }
};

class PluginList
{
public:
  void enableESP(const QString& name) { g_calls << "esp " + name; }
};

#define ORGANIZERCORE_H
class OrganizerCore
{
public:
  Profile* profile = nullptr;
  MOBase::IPluginGame* game = nullptr;
  GameFeatures features;
  PluginList plugins;

  Profile* currentProfile() const { return profile; }
  MOBase::IPluginGame* managedGame() const { return game; }
  const GameFeatures& gameFeatures() const { return features; }
  PluginList* pluginList() { return &plugins; }
  void refreshLists() { g_calls << "refreshLists"; }
  void saveCurrentLists() { g_calls << "saveCurrentLists"; }
};

#define MODINFO_H
class ModInfo
{
public:
  static QStringList names;
  static unsigned int getIndex(const QString& name)
  {
    const int i = names.indexOf(name);
    return i < 0 ? UINT_MAX : static_cast<unsigned int>(i);
  }
};
QStringList ModInfo::names;

// ---- the stand-ins for the shell

namespace
{
std::vector<QStringList> g_deletes;
std::vector<bool> g_recycled;
// files the stand-in Recycle Bin leaves (in use)
QStringList g_keep;
QStringList g_explored;
}  // namespace

bool testShellDelete(const QStringList& files, bool recycle)
{
  g_deletes.push_back(files);
  g_recycled.push_back(recycle);
  for (const QString& f : files) {
    if (QDir::isAbsolutePath(f) && !g_keep.contains(f)) {
      QFile::remove(f);
    }
  }
  return true;
}

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

// where the pointer is, and whether Windows has a screen: set by the test (the user's
// pointer is never moved)
namespace
{
std::optional<QPoint> g_pointer;
bool g_noScreen = false;
}  // namespace

struct TestCursor
{
  static QPoint pos() { return g_pointer ? *g_pointer : QCursor::pos(); }
};

struct TestScreens
{
  static QScreen* primaryScreen()
  {
    return g_noScreen ? nullptr : QGuiApplication::primaryScreen();
  }
};

// "Open in Explorer" is also asked for with nothing selected
#define private public
#include "savestab.h"
#undef private

#define shellDelete testShellDelete
#define shell testshell
#define QCursor TestCursor
#define QGuiApplication TestScreens
#include "savestab.cpp"
#undef QGuiApplication
#undef QCursor
#undef shell
#undef shellDelete

namespace
{
QString g_root;

// "<character>_<number>.ess" with a script extender's file beside it when there is one
class Save : public MOBase::ISaveGame
{
public:
  explicit Save(const QString& path) : m_path(path) {}
  QString getFilepath() const override { return m_path; }
  QDateTime getCreationTime() const override
  {
    const int day = QFileInfo(m_path).completeBaseName().section('_', -1).toInt();
    return QDateTime(QDate(2026, 3, std::clamp(day, 1, 28)), QTime(12, 0), QTimeZone::UTC);
  }
  QString getName() const override { return QFileInfo(m_path).completeBaseName(); }
  QString getSaveGroupIdentifier() const override { return {}; }
  QStringList allFiles() const override
  {
    QStringList files{m_path};
    const QString extra = QFileInfo(m_path).absolutePath() + "/" + getName() + ".skse";
    if (QFile::exists(extra)) {
      files << extra;
    }
    return files;
  }

private:
  QString m_path;
};

class Game : public uitest::FakeGame
{
public:
  QString m_short = "skyrimse";
  QString m_saves;
  QString m_docs;
  QStringList m_ini = {"Skyrim.ini", "SkyrimCustom.ini"};
  mutable int listed = 0;
  bool fail = false;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return m_short; }
  QDir savesDirectory() const override { return m_saves.isNull() ? QDir() : QDir(m_saves); }
  QDir documentsDirectory() const override { return QDir(m_docs); }
  QStringList iniFiles() const override { return m_ini; }
  std::vector<std::shared_ptr<const MOBase::ISaveGame>>
  listSaves(QDir folder) const override
  {
    ++listed;
    if (fail) {
      throw std::runtime_error("the save folder can't be read");
    }
    std::vector<std::shared_ptr<const MOBase::ISaveGame>> result;
    QDirIterator it(folder.absolutePath(), {"*.ess"}, QDir::Files,
                    QDirIterator::Subdirectories);
    QStringList found;
    while (it.hasNext()) {
      found << it.next();
    }
    found.sort();
    for (const QString& path : found) {
      result.push_back(std::make_shared<Save>(path));
    }
    return result;
  }
};

class Mappings : public LocalSavegames
{
public:
  MappingType result;
  mutable QString asked;
  MappingType mappings(const QDir& profileSaveDir) const override
  {
    asked = profileSaveDir.absolutePath();
    return result;
  }
  bool prepareProfile(IProfile*) override { return true; }
};

int g_widgetsMade = 0;

class InfoWidget : public MOBase::ISaveGameInfoWidget
{
public:
  static QString shown;
  using ISaveGameInfoWidget::ISaveGameInfoWidget;
  void setSave(MOBase::ISaveGame const& save) override { shown = save.getName(); }
};
QString InfoWidget::shown;

class Info : public SaveGameInfo
{
public:
  MissingAssets missing;
  bool noWidget = false;
  MissingAssets getMissingAssets(MOBase::ISaveGame const&) const override { return missing; }
  MOBase::ISaveGameInfoWidget* getSaveGameWidget(QWidget* parent) const override
  {
    if (noWidget) {
      return nullptr;
    }
    ++g_widgetsMade;
    auto* w = new InfoWidget(parent);
    w->setWindowFlags(Qt::ToolTip);
    w->resize(200, 100);
    return w;
  }
};

// answers the menus: remembers their entries and chooses one by its text
class MenuPicker : public QObject
{
public:
  std::deque<QString> choose;
  QStringList entries;
  // run while a menu is open
  std::function<void()> whileOpen;
  int menus = 0;

  MenuPicker()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      m_timer.start();
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu) {
        return;
      }
      ++menus;
      if (whileOpen) {
        auto f = std::move(whileOpen);
        whileOpen = nullptr;
        f();
      }
      entries.clear();
      const QString wanted = choose.empty() ? QString() : choose.front();
      if (!choose.empty()) {
        choose.pop_front();
      }
      QAction* target = nullptr;
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        entries << a->text();
        if (!wanted.isEmpty() && a->text() == wanted) {
          target = a;
        }
      }
      if (target) {
        menu->setActiveAction(target);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &enter);
      } else {
        menu->close();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

struct Rig
{
  Game game;
  Profile profile;
  OrganizerCore core;
  std::shared_ptr<Mappings> mappings = std::make_shared<Mappings>();
  std::shared_ptr<Info> info         = std::make_shared<Info>();
  std::unique_ptr<QWidget> window;
  Ui::MainWindow ui;
  QWidget* other = nullptr;
  std::unique_ptr<SavesTab> tab;

  // sideBySide: the Saves page's layout isn't the vertical one the footer goes into
  explicit Rig(bool sideBySide = false)
  {
    const QString root = kit::scratch("savestab");
    g_calls.clear();
    g_deletes.clear();
    g_recycled.clear();
    g_keep.clear();
    g_explored.clear();
    kit::logLines().clear();
    ModInfo::names = {"ModA", "ModB"};

    game.m_saves   = root + "/documents/Saves";
    game.m_docs    = root + "/documents";
    profile.m_path = root + "/profile";
    QDir().mkpath(game.m_saves);
    QDir().mkpath(profile.m_path);
    core.profile = &profile;
    core.game    = &game;
    core.features.map[typeid(LocalSavegames)] = mappings;
    core.features.map[typeid(SaveGameInfo)]   = info;

    window       = std::make_unique<QWidget>();
    auto* layout = new QVBoxLayout(window.get());
    ui.tabWidget = new QTabWidget(window.get());
    layout->addWidget(ui.tabWidget);
    ui.savesTab     = new QWidget;
    QBoxLayout* inner =
        sideBySide ? static_cast<QBoxLayout*>(new QHBoxLayout(ui.savesTab))
                   : new QVBoxLayout(ui.savesTab);
    ui.savegameList = new QTreeWidget(ui.savesTab);
    ui.savegameList->setColumnCount(2);
    ui.savegameList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui.savegameList->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui.savegameList->setContextMenuPolicy(Qt::CustomContextMenu);
    ui.savegameList->setRootIsDecorated(false);
    inner->addWidget(ui.savegameList);
    other = new QWidget;
    ui.tabWidget->addTab(ui.savesTab, "Saves");
    ui.tabWidget->addTab(other, "Other");
    window->resize(600, 400);
    tab = std::make_unique<SavesTab>(window.get(), core, &ui);
  }

  void refresh()
  {
    tab->refreshSaveList();
    QApplication::processEvents();
  }

  QStringList names()
  {
    QStringList result;
    for (int i = 0; i < ui.savegameList->topLevelItemCount(); ++i) {
      result << ui.savegameList->topLevelItem(i)->text(0);
    }
    return result;
  }

  void select(const QStringList& wanted)
  {
    ui.savegameList->clearSelection();
    for (int i = 0; i < ui.savegameList->topLevelItemCount(); ++i) {
      auto* item = ui.savegameList->topLevelItem(i);
      if (wanted.contains(item->text(0))) {
        item->setSelected(true);
      }
    }
  }

  void pressDelete()
  {
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(ui.savegameList, &key);
  }

  QPoint position(const QString& name)
  {
    for (int i = 0; i < ui.savegameList->topLevelItemCount(); ++i) {
      auto* item = ui.savegameList->topLevelItem(i);
      if (item->text(0) == name) {
        return ui.savegameList->visualItemRect(item).center();
      }
    }
    return {};
  }

  void menuAt(const QPoint& pos) { emit ui.savegameList->customContextMenuRequested(pos); }

  QString route()
  {
    auto* label = ui.savesTab->findChild<QLabel*>("savesRouteLabel");
    return static_cast<FluentPanels::ElidedLabel*>(label)->fullText();
  }

  QString routeTip() { return ui.savesTab->findChild<QLabel*>("savesRouteLabel")->toolTip(); }

  QLabel* empty() { return ui.savegameList->findChild<QLabel*>("savesEmptyLabel"); }

  QString save(const QString& name, const QString& folder = {})
  {
    const QString path = (folder.isEmpty() ? game.m_saves : folder) + "/" + name + ".ess";
    kit::write(path, name.toUtf8());
    return path;
  }
};

// ---- which folder is read

void folders()
{
  Rig r;
  // the game's own, without INI files
  r.game.m_ini = {};
  CHECK(r.tab->currentSavesDir().absolutePath() == r.game.m_saves);
  // INI files that don't say: the game's own
  r.game.m_ini = {"Skyrim.ini", "SkyrimCustom.ini"};
  CHECK(r.tab->currentSavesDir().absolutePath() == r.game.m_saves);
  // the profile's INI says where, relative to the game's documents
  kit::write(r.profile.m_path + "/Skyrim.ini",
             "[General]\r\nSLocalSavePath=Mine\\\r\n");
  CHECK(QDir::cleanPath(r.tab->currentSavesDir().absolutePath()) ==
        r.game.m_docs + "/Mine");
  // the Custom INI wins
  kit::write(r.profile.m_path + "/SkyrimCustom.ini",
             "[General]\r\nSLocalSavePath=Custom\\\r\n");
  CHECK(QDir::cleanPath(r.tab->currentSavesDir().absolutePath()) ==
        r.game.m_docs + "/Custom");

  // the profile's own saves: where the game plugin maps them
  r.profile.m_local   = true;
  const QString local = r.profile.m_path + "/saves";
  r.mappings->result  = {{local + "/other", r.game.m_docs + "/Other", true, false},
                         {local + "/file", r.game.m_saves, false, false},
                         {local + "/mapped", r.game.m_saves + "/", true, false}};
  CHECK(r.tab->currentSavesDir().absolutePath() == local + "/mapped");
  CHECK(r.mappings->asked == local);
  // no mapping: the profile's saves folder
  r.mappings->result.clear();
  CHECK(r.tab->currentSavesDir().absolutePath() == local);
  r.core.features.map.erase(typeid(LocalSavegames));
  CHECK(r.tab->currentSavesDir().absolutePath() == local);
  // Elden Ring maps its own route: without one the game's folder is read
  r.game.m_short = "eldenring";
  CHECK(r.tab->currentSavesDir().absolutePath() == r.game.m_saves);
}

// ---- the list

void list()
{
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_3");
  r.save("Hero_9");
  r.save("Mage_5");

  // another tab: nothing is read
  r.ui.tabWidget->setCurrentWidget(r.other);
  r.refresh();
  CHECK(r.game.listed == 0);

  r.ui.tabWidget->setCurrentWidget(r.ui.savesTab);
  // two requests together read once
  r.tab->refreshSaveList();
  r.refresh();
  CHECK(r.game.listed == 1);
  // newest first
  CHECK(r.names() == QStringList({"Hero_9", "Mage_5", "Hero_3"}));
  CHECK(r.ui.savegameList->columnCount() == 3);
  CHECK(r.ui.savegameList->isColumnHidden(1));
  CHECK(r.ui.savegameList->topLevelItem(0)->text(2) ==
        QLocale().toString(QDateTime(QDate(2026, 3, 9), QTime(12, 0), QTimeZone::UTC)
                               .toLocalTime(),
                           QLocale::ShortFormat));
  CHECK(r.empty()->isHidden());
  CHECK(r.route() == "The game's saves");
  CHECK(r.routeTip() == QDir::toNativeSeparators(r.game.m_saves));

  // a folder that can't be read: said; what was listed stays
  r.game.fail = true;
  r.refresh();
  CHECK(r.names().size() == 3);
  CHECK(kit::logHas("the save folder can't be read"));
  // another folder (a profile change) that can't be read: the old folder's
  // saves are not shown, nor deleted, under the new one
  r.profile.m_local = true;
  r.refresh();
  CHECK(r.names().isEmpty());
  CHECK(!r.empty()->isHidden() &&
        r.empty()->text() == "The saves in this folder couldn't be read.");
  {
    kit::DialogCloser closer;
    r.ui.savegameList->selectAll();
    r.pressDelete();
    CHECK(closer.texts.empty() && g_deletes.empty());
  }
  r.profile.m_local = false;
  r.game.fail       = false;
  r.refresh();
  CHECK(r.names().size() == 3);

  // no saves
  QDir(r.game.m_saves).removeRecursively();
  QDir().mkpath(r.game.m_saves);
  r.refresh();
  CHECK(r.names().isEmpty());
  CHECK(!r.empty()->isHidden() && r.empty()->text() == "No saves in this folder yet.");

  // whose saves they are
  r.profile.m_local = true;
  r.refresh();
  CHECK(r.route() == "This profile's own saves");
  r.mappings->result = {{r.profile.m_path, r.game.m_saves, true, false}};
  r.refresh();
  CHECK(r.route() == "This profile's own saves");
  r.mappings->result = {{r.game.m_docs + "/Elsewhere", r.game.m_saves, true, false}};
  r.refresh();
  CHECK(r.route() == "Shared saves");
  r.game.m_short     = "eldenring";
  r.mappings->result = {};
  r.refresh();
  CHECK(r.route() == "Steam's saves");
  CHECK(r.routeTip().startsWith("The game's saves, shared with Steam"));

  // opening the folder makes it first, so Explorer doesn't open the one above
  r.game.m_short     = "skyrimse";
  r.mappings->result = {{r.game.m_docs + "/NotYet", r.game.m_saves, true, false}};
  r.refresh();
  g_explored.clear();
  r.ui.savesTab->findChild<QPushButton*>("savesOpenFolder")->click();
  CHECK(QFileInfo(r.game.m_docs + "/NotYet").isDir());
  CHECK(g_explored == QStringList({r.game.m_docs + "/NotYet"}));
  // the refresh button
  const int listed = r.game.listed;
  r.ui.savesTab->findChild<QPushButton*>("savesRefresh")->click();
  QApplication::processEvents();
  CHECK(r.game.listed == listed + 1);

  // a game without a saves folder: nothing to show or open
  r.game.m_saves     = QString();
  r.profile.m_local  = false;
  r.save("x", r.game.m_docs);
  r.refresh();
  CHECK(r.names().isEmpty());
  CHECK(r.route().isEmpty());
  CHECK(!r.ui.savesTab->findChild<QPushButton*>("savesOpenFolder")->isEnabled());
  CHECK(r.empty()->text() == "This game has no saves MO2 can show.");
  g_explored.clear();
  r.ui.savesTab->findChild<QPushButton*>("savesOpenFolder")->setEnabled(true);
  r.ui.savesTab->findChild<QPushButton*>("savesOpenFolder")->click();
  CHECK(g_explored.isEmpty());
}

// ---- deleting

void deleting()
{
  Rig r;
  r.game.m_ini = {};
  const QString nine  = r.save("Hero_9");
  const QString extra = r.game.m_saves + "/Hero_9.skse";
  kit::write(extra, "se");
  const QString five  = r.save("Mage_5");
  const QString three = r.save("Hero_3");
  r.refresh();
  kit::DialogCloser closer;

  // nothing selected: no question
  r.pressDelete();
  CHECK(closer.texts.empty() && g_deletes.empty());
  // another key does nothing
  r.select({"Hero_9"});
  QKeyEvent other(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier);
  QApplication::sendEvent(r.ui.savegameList, &other);
  CHECK(closer.texts.empty() && g_deletes.empty());

  // No (the default)
  r.pressDelete();
  CHECK(closer.texts.size() == 1);
  CHECK(closer.texts.back().contains("<li>Hero_9</li>"));
  CHECK(!closer.texts.back().contains("Mage_5"));
  CHECK(!closer.texts.back().contains("Steam"));
  CHECK(g_deletes.empty() && QFileInfo::exists(nine));

  // Yes: exactly the selected saves' files, to the Recycle Bin
  closer.answers = {QMessageBox::Yes};
  r.select({"Hero_9", "Hero_3"});
  r.pressDelete();
  CHECK(g_deletes.size() == 1);
  QStringList sent = g_deletes.back();
  sent.sort();
  CHECK(sent == QStringList({three, nine, extra}));
  CHECK(g_recycled.back());
  CHECK(!QFileInfo::exists(nine) && !QFileInfo::exists(extra) && !QFileInfo::exists(three));
  CHECK(QFileInfo::exists(five));
  QApplication::processEvents();
  CHECK(r.names() == QStringList({"Mage_5"}));
  CHECK(closer.texts.size() == 2);   // nothing stayed, nothing more said

  // a save in use stays: said, and listed again
  g_keep         = {five};
  closer.answers = {QMessageBox::Yes, QMessageBox::Ok};
  r.select({"Mage_5"});
  r.pressDelete();
  QApplication::processEvents();
  CHECK(closer.texts.size() == 4);
  CHECK(closer.texts.back().contains("Some of these saves are still there"));
  CHECK(r.names() == QStringList({"Mage_5"}));
  g_keep.clear();

  // more than ten: the rest are counted
  for (int i = 10; i < 22; ++i) {
    r.save(QString("Many_%1").arg(i));
  }
  r.refresh();
  r.ui.savegameList->selectAll();
  closer.answers = {QMessageBox::No};
  r.pressDelete();
  CHECK(closer.texts.back().count("<li>") == 11);
  CHECK(closer.texts.back().contains("3 more"));

  // Elden Ring: told apart by their folder, and warned when they are Steam's own
  Rig er;
  er.game.m_short = "eldenring";
  er.game.m_ini   = {};
  er.save("ER0000_1", er.game.m_saves + "/765 & co");
  er.refresh();
  er.select({"ER0000_1"});
  closer.answers = {QMessageBox::No};
  er.pressDelete();
  CHECK(closer.texts.back().contains("<li>765 &amp; co/ER0000_1.ess</li>"));
  CHECK(closer.texts.back().contains("Steam saves"));
  // the profile's own route has no warning
  er.profile.m_local  = true;
  er.mappings->result = {{er.profile.m_path + "/saves", er.game.m_saves, true, false}};
  er.save("ER0000_2", er.profile.m_path + "/saves/765");
  er.refresh();
  er.select({"ER0000_2"});
  closer.answers = {QMessageBox::No};
  er.pressDelete();
  CHECK(closer.texts.back().contains("765/ER0000_2.ess"));
  CHECK(!closer.texts.back().contains("Steam saves"));
}

void staleAndRelativeSaves()
{
  Rig r;
  r.game.m_ini = {};
  const QString path = r.save("Hero_9");
  const QString extra = r.game.m_saves + "/Hero_9.skse";
  kit::write(extra, "companion");
  r.refresh();
  r.select({"Hero_9"});
  kit::DialogCloser closer;

  // A new route was selected while the old list is still on screen.
  r.profile.m_local = true;
  r.tab->refreshSaveList();
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  CHECK(closer.texts.empty() && g_deletes.empty());
  CHECK(QFile::exists(path) && QFile::exists(extra));

  // Switching routes in the nested confirmation loop also cancels deletion.
  r.profile.m_local = false;
  r.refresh();
  r.select({"Hero_9"});
  QTimer::singleShot(0, [&r] { r.profile.m_local = true; });
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  CHECK(g_deletes.empty());
  CHECK(QFile::exists(path) && QFile::exists(extra));

  // ISaveGame also permits paths relative to the queried folder.
  class RelativeSave : public Save
  {
  public:
    RelativeSave() : Save("Hero_9.ess") {}
    QStringList allFiles() const override { return {"Hero_9.ess", "Hero_9.skse"}; }
  };
  r.profile.m_local = false;
  r.refresh();
  r.select({"Hero_9"});
  r.tab->m_SaveGames = {std::make_shared<RelativeSave>()};
  r.tab->openInExplorer();
  CHECK(g_explored == QStringList({path}));
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  CHECK(g_deletes.size() == 1 && g_deletes.front() == QStringList({path, extra}));
}

void groupedSaves()
{
  Rig r;
  r.game.m_ini = {};
  const QString root = r.game.m_saves;
  for (const QString& name : QStringList{"", ".", root, "..", "../Other.ess",
                                        r.profile.m_path + "/outside.ess"}) {
    SaveGameFiles group;
    CHECK(!group.collect(QDir(root), {name}));
    CHECK(group.files.isEmpty() && group.folders.isEmpty());
  }

  class FolderSave : public Save
  {
  public:
    FolderSave() : Save("Hero_9") {}
    QStringList allFiles() const override { return {"Hero_9/SaveGame.inf", "Hero_9"}; }
  };
  const QString other  = r.save("Hero_9");
  const QString folder = root + "/Hero_9";
  CHECK(QDir().mkpath(folder));
  kit::write(folder + "/SaveGame.inf", "save");
  kit::write(folder + "/keep.txt", "unrelated");
  r.refresh();
  r.select({"Hero_9"});
  r.tab->m_SaveGames = {std::make_shared<FolderSave>()};
  kit::DialogCloser closer;
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  CHECK(g_deletes.size() == 1 &&
        g_deletes.front() == QStringList({folder + "/SaveGame.inf"}));
  CHECK(!QFile::exists(folder + "/SaveGame.inf"));
  CHECK(QFile::exists(other) && QFile::exists(folder + "/keep.txt"));
}

// ---- the right-click menu

void menu()
{
  Rig r;
  r.game.m_ini = {};
  const QString nine = r.save("Hero_9");
  r.save("Mage_5");
  r.window->show();
  r.refresh();
  MenuPicker picker;
  kit::DialogCloser closer;

  // nothing selected, or a click on no save: no menu
  r.menuAt(r.position("Hero_9"));
  CHECK(picker.menus == 0);
  r.select({"Hero_9"});
  r.menuAt(QPoint(5, r.ui.savegameList->viewport()->height() - 3));
  CHECK(picker.menus == 0);

  r.menuAt(r.position("Hero_9"));
  CHECK(picker.menus == 1);
  CHECK(picker.entries.contains("Show in folder"));
  CHECK(picker.entries.contains("Delete…"));
  CHECK(!picker.entries.contains("Restore required plugins…"));

  picker.choose = {"Show in folder"};
  r.menuAt(r.position("Hero_9"));
  CHECK(g_explored == QStringList({nine}));

  r.select({"Hero_9", "Mage_5"});
  picker.choose  = {"Delete 2 saves…"};
  closer.answers = {QMessageBox::Yes};
  r.menuAt(r.position("Mage_5"));
  CHECK(g_deletes.size() == 1 && g_deletes.back().size() == 2);
  CHECK(!QFileInfo::exists(nine));

  // a save that misses plugins offers to restore them
  r.save("Hero_9");
  r.refresh();
  r.info->missing = {{"a.esp", {"ModB"}}};
  r.select({"Hero_9"});
  r.menuAt(r.position("Hero_9"));
  CHECK(picker.entries.contains("Restore required plugins…"));

  // a refresh that comes while the menu is open waits for it to close
  const int listed = r.game.listed;
  picker.whileOpen = [&] {
    r.save("New_20");
    QTest::qWait(900);   // the watcher and its delay
    CHECK(r.game.listed == listed);
  };
  r.menuAt(r.position("Hero_9"));
  QTest::qWait(50);
  CHECK(r.game.listed == listed + 1);
  CHECK(r.names().contains("New_20"));
}

// ---- restoring a save's plugins

void restoring()
{
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_9");
  r.window->show();
  r.refresh();
  r.info->missing = {{"a.esp", {"ModB", "ModA"}},
                     {"b.esp", {"<overwrite>"}},
                     {"c.esp", {"<data>"}},
                     {"gone.esp", {}}};
  MenuPicker picker;
  r.select({"Hero_9"});

  // the window's rows, then cancel: nothing changes
  QStringList choices;
  bool accept = false;
  QStringList told;
  QTimer dialogs;
  dialogs.setInterval(15);
  QObject::connect(&dialogs, &QTimer::timeout, [&] {
    dialogs.start();
    QWidget* w = QApplication::activeModalWidget();
    if (auto* d = qobject_cast<ActivateModsDialog*>(w)) {
      auto* table = d->findChild<QTableWidget*>("modsTable");
      choices.clear();
      for (int row = 0; row < table->rowCount(); ++row) {
        QString line = static_cast<QLabel*>(table->cellWidget(row, 0))->text() + ":";
        if (auto* combo = qobject_cast<QComboBox*>(table->cellWidget(row, 1))) {
          for (int i = 0; i < combo->count(); ++i) {
            line += " " + combo->itemText(i);
          }
        } else {
          line += " " + static_cast<QLabel*>(table->cellWidget(row, 1))->text();
        }
        choices << line;
      }
      accept ? d->accept() : d->reject();
    } else if (auto* box = qobject_cast<QMessageBox*>(w)) {
      told << box->text();
      box->accept();
    }
  });
  dialogs.start();

  picker.choose = {"Restore required plugins…"};
  r.menuAt(r.position("Hero_9"));
  CHECK(choices == QStringList({"a.esp: ModB ModA", "b.esp: Overwrite", "c.esp: Game folder",
                                "gone.esp: not found"}));
  CHECK(g_calls.isEmpty());

  // accepted: the chosen mods on (the game's folder and Overwrite aren't mods), then their
  // plugins, then both lists saved; what no mod has is said
  accept        = true;
  picker.choose = {"Restore required plugins…"};
  r.menuAt(r.position("Hero_9"));
  CHECK(g_calls == QStringList({"mod 1 on", "writeModlist", "refreshLists", "esp a.esp",
                                "esp b.esp", "esp c.esp", "saveCurrentLists"}));
  CHECK(told.size() == 1 && told.value(0).endsWith("gone.esp"));
}

// ---- the card shown over a save

void hovering()
{
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_9");
  r.save("Mage_5");
  r.refresh();
  g_widgetsMade = 0;
  auto* first   = r.ui.savegameList->topLevelItem(0);
  auto* second  = r.ui.savegameList->topLevelItem(1);

  // only while MO2's window has the focus
  emit r.ui.savegameList->itemEntered(first, 0);
  CHECK(g_widgetsMade == 0);
  r.window->show();
  r.window->activateWindow();
  QTest::qWait(50);
  CHECK(r.window->isActiveWindow());

  emit r.ui.savegameList->itemEntered(first, 0);
  CHECK(g_widgetsMade == 1 && InfoWidget::shown == "Hero_9");
  emit r.ui.savegameList->itemEntered(first, 0);
  emit r.ui.savegameList->itemEntered(second, 0);
  CHECK(g_widgetsMade == 1 && InfoWidget::shown == "Mage_5");
  // leaving the list closes it
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(r.ui.savegameList, &leave);
  QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  emit r.ui.savegameList->itemEntered(first, 0);
  CHECK(g_widgetsMade == 2);
  emit r.ui.savegameList->itemEntered(nullptr, 0);
  QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  // a game with no card
  r.info->noWidget = true;
  emit r.ui.savegameList->itemEntered(first, 0);
  CHECK(g_widgetsMade == 2);
  r.core.features.map.erase(typeid(SaveGameInfo));
  emit r.ui.savegameList->itemEntered(first, 0);
  CHECK(g_widgetsMade == 2);
}

// the card beside a save stays on the screen: at the pointer's other side near the right
// or the bottom edge, also without a screen to ask
void hoveringAtTheEdges()
{
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_9");
  r.refresh();
  r.window->show();
  r.window->activateWindow();
  QTest::qWait(50);
  auto* first = r.ui.savegameList->topLevelItem(0);

  const auto card = [&]() -> QWidget* {
    for (QWidget* w : QApplication::allWidgets()) {
      if (dynamic_cast<InfoWidget*>(w) && w->isVisible()) {
        return w;
      }
    }
    return nullptr;
  };
  const auto hover = [&](const QPoint& at) {
    g_pointer = at;
    emit r.ui.savegameList->itemEntered(first, 0);
    QWidget* w         = card();
    const QPoint where = w ? w->pos() : QPoint();
    const QSize size   = w ? w->size() : QSize();
    CHECK(w != nullptr);
    return std::pair<QPoint, QSize>(where, size);
  };
  const auto leave = [&] {
    QEvent e(QEvent::Leave);
    QApplication::sendEvent(r.ui.savegameList, &e);
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  };

  // no screen to ask: a 1920x1080 one is taken
  g_noScreen = true;
  auto [middle, size] = hover(QPoint(100, 100));
  CHECK(middle == QPoint(105, 120));
  leave();
  const QPoint corner(1915, 1075);
  auto [flipped, size2] = hover(corner);
  CHECK(flipped == corner - QPoint(size2.width() + 2, size2.height() + 10));
  leave();
  g_noScreen = false;

  const QRect screen = QGuiApplication::primaryScreen()->geometry();
  const QPoint end   = screen.bottomRight() - QPoint(2, 2);
  auto [inside, size3] = hover(end);
  CHECK(inside == end - QPoint(size3.width() + 2, size3.height() + 10));
  leave();
  g_pointer.reset();
}

// a page without the layout for the footer has none; Tester mode records what is listed
void footerAndEvents()
{
  {
    Rig r(true);
    r.game.m_ini = {};
    r.save("Hero_9");
    r.refresh();
    CHECK(r.names() == QStringList({"Hero_9"}));
    CHECK(r.ui.savesTab->findChild<QLabel*>("savesRouteLabel") == nullptr);
    // nothing selected: nothing to show in Explorer
    r.ui.savegameList->clearSelection();
    r.tab->openInExplorer();
    CHECK(g_explored.isEmpty());
  }

  const QString events = kit::scratch("savestab-events");
  TesterEvents::setDirectory(events);
  TesterEvents::setActive(true);
  const auto written = [] {
    QFile file(TesterEvents::eventsFile());
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_9");
  r.refresh();
  CHECK(written().contains("saves.list"));
  CHECK(written().contains("1 saves, the game's saves"));
  r.profile.m_local  = true;
  r.mappings->result = {};
  r.save("Mage_5", r.profile.m_path + "/saves");
  r.refresh();
  CHECK(written().contains("saves, profile's own saves"));
  TesterEvents::setActive(false);
  TesterEvents::setDirectory({});
}

// ---- watching the folder

void watching()
{
  Rig r;
  r.game.m_ini = {};
  r.save("Hero_9");
  r.refresh();
  CHECK(r.names() == QStringList({"Hero_9"}));

  r.save("Mage_5");
  QTest::qWait(1200);
  CHECK(r.names() == QStringList({"Hero_9", "Mage_5"}) ||
        r.names() == QStringList({"Mage_5", "Hero_9"}));

  // stopped: no more reading
  r.tab->stopMonitorSaves();
  int listed = r.game.listed;
  r.save("Late_20");
  QTest::qWait(900);
  CHECK(r.game.listed == listed);

  // Elden Ring: a new save route in the profile's folder reads again, other files there don't
  r.game.m_short      = "eldenring";
  r.profile.m_local   = true;
  r.mappings->result  = {{r.profile.m_path + "/saves", r.game.m_saves, true, false}};
  QDir().mkpath(r.profile.m_path + "/saves");
  r.refresh();
  listed = r.game.listed;
  kit::write(r.profile.m_path + "/modlist.txt", "+ModA");
  QTest::qWait(900);
  CHECK(r.game.listed == listed);
  kit::write(r.profile.m_path + "/" + EldenRingSaveSettings::ConfigFilename, "[Save]\n");
  QTest::qWait(1200);
  CHECK(r.game.listed == listed + 1);

  r.refresh();
  listed = r.game.listed;
  kit::write(r.profile.m_path + "/saves/ER_2.ess", "x");
  QTest::qWait(1200);
  CHECK(r.game.listed == listed + 1);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("savestab_test");
  MOBase::TutorialManager::init(QString(), nullptr);
  g_root = kit::scratch("savestab");

  const std::pair<const char*, void (*)()> parts[] = {
      {"folders", folders},     {"list", list},         {"deleting", deleting},
      {"staleAndRelativeSaves", staleAndRelativeSaves},
      {"groupedSaves", groupedSaves},
      {"menu", menu},           {"restoring", restoring}, {"hovering", hovering},
      {"watching", watching},   {"edges", hoveringAtTheEdges},
      {"footerAndEvents", footerAndEvents}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("savestab_test");
}

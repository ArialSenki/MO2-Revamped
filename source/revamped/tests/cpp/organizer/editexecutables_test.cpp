// MO2 Revamped: tests for editexecutablesdialog.cpp (not shipped), the Programs window: what it
// shows, what Apply, OK and Cancel store in the instance's list and in the profiles' settings (the
// mod for new files and the forced libraries follow a renamed program and go with a removed one),
// adding, duplicating, ordering and removing programs. The real ExecutablesList, profiles and
// Settings on a temporary instance; the core, the mods, the game, the file pickers, the forced
// libraries window and the desktop shortcut are stand-ins. editexecutablesdialog.cpp is part of
// this source: Explorer is a stand-in.
// Build and run: coverage.ps1 -Only organizer -OnlyTests editexecutables_test
#include "executableslist.h"
#include "filedialogmemory.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "envshortcut.h"
#include "game_features.h"
#include "instancemanager.h"
#include "menuutils.h"
#include "profile.h"
#include "profilehost.h"
#include "selfupdater.h"
#include "settings.h"
#include "spawn.h"
#include "test_fakes.h"
#include "test_modinfo.h"
#include "testkit.h"
#include "testlog.h"

#include <tutorabledialog.h>
#include <tutorialmanager.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <deque>
#include <typeindex>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- the mods the list has, and the core

#define MODLIST_H
class ModList
{
public:
  QStringList names;
  QStringList allMods() const { return names; }
};

#define ORGANIZERCORE_H
class OrganizerCore
{
public:
  ExecutablesList executables;
  Profile* profile       = nullptr;
  ModList mods;
  IPluginGame* game      = nullptr;
  Settings* m_settings   = nullptr;
  GameFeatures* features = nullptr;
  int listsSet           = 0;

  ExecutablesList* executablesList() { return &executables; }
  Profile* currentProfile() const { return profile; }
  bool deploymentSupported(const QString&) const { return false; }
  ModList* modList() { return &mods; }
  IPluginGame* managedGame() const { return game; }
  Settings& settings() { return *m_settings; }
  GameFeatures& gameFeatures() { return *features; }
  void setExecutablesList(const ExecutablesList& list)
  {
    executables = list;
    ++listsSet;
  }
};

// ---- the window of the forced libraries

#define FORCEDLOADDIALOG_H
namespace
{
QList<ExecutableForcedLoadSetting> g_librariesShown;
// what the window answers: unset cancels
std::optional<QList<ExecutableForcedLoadSetting>> g_librariesChosen;
}  // namespace

class ForcedLoadDialog : public QDialog
{
public:
  ForcedLoadDialog(const IPluginGame*, QWidget*) {}
  void setValues(QList<ExecutableForcedLoadSetting>& values) { g_librariesShown = values; }
  QList<ExecutableForcedLoadSetting> values() { return *g_librariesChosen; }
  int exec() override { return g_librariesChosen ? Accepted : Rejected; }
};

// ---- what the window and the settings ask of the rest of the program

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

ModInfo::Ptr ModInfo::getByName(const QString& name)
{
  const unsigned int index = getIndex(name);
  return index == UINT_MAX ? ModInfo::Ptr() : getByIndex(index);
}

bool ModInfo::hasAnyOfTheseFlags(std::vector<ModInfo::EFlag> flags) const
{
  return std::any_of(flags.begin(), flags.end(), [this](ModInfo::EFlag f) {
    return hasFlag(f);
  });
}

namespace
{
// the file pickers: what the next one answers (empty: cancelled)
QString g_pickFile;
QString g_pickFolder;
QString g_java;
QStringList g_explored;
QStringList g_shortcuts;
bool g_shortcutExists = false;
}  // namespace

QString FileDialogMemory::getOpenFileName(const QString&, QWidget*, const QString&,
                                          const QString&, const QString&, QString*,
                                          QFileDialog::Options, QSize, bool)
{
  return g_pickFile.isEmpty() ? QString() : g_pickFile;
}

QString FileDialogMemory::getExistingDirectory(const QString&, QWidget*, const QString&,
                                               const QString&, QFileDialog::Options)
{
  return g_pickFolder.isEmpty() ? QString() : g_pickFolder;
}

namespace spawn
{
QString findJavaInstallation(const QString&)
{
  return g_java;
}
}  // namespace spawn

namespace env
{
Shortcut::Shortcut(const Executable& exe) : m_iconIndex(0)
{
  m_name = exe.title();
}

bool Shortcut::exists(Locations) const
{
  return g_shortcutExists;
}

bool Shortcut::toggle(Locations)
{
  g_shortcuts << m_name;
  g_shortcutExists = !g_shortcutExists;
  return true;
}
}  // namespace env

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString&)
    : QDialog(parent), m_body(new QVBoxLayout(this)), m_text(nullptr), m_buttons(nullptr)
{
  setObjectName(objectName);
  setWindowTitle(title);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool)
{
  auto* b = new QPushButton(text, this);
  m_body->addWidget(b);
  return b;
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

#define shell testshell
#include "editexecutablesdialog.cpp"
#undef shell

// ---- the profile host and the game's features

namespace
{
class Host : public IProfileHost
{
public:
  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList&) override
  {
    return {};
  }
  void showIniRestoredNotice(const QString&, const QString&) override {}
};

Host g_host;
}  // namespace

IProfileHost& profileHost()
{
  return g_host;
}

GameFeatures::GameFeatures(PluginContainer* plugins, IPluginHost*)
    : m_pluginContainer(*plugins)
{}

GameFeatures::~GameFeatures() {}

std::shared_ptr<MOBase::GameFeature> GameFeatures::gameFeature(const std::type_info&) const
{
  return nullptr;
}

namespace
{
QString g_root;

class Game : public uitest::FakeGame
{
public:
  QList<ExecutableInfo> programs;
  QList<ExecutableForcedLoadSetting> forced;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return "skyrimse"; }
  QList<ExecutableInfo> executables() const override { return programs; }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return forced;
  }
  QDir gameDirectory() const override { return QDir(g_root + "/game"); }
  QDir dataDirectory() const override { return QDir(g_root + "/game/Data"); }
};

// answers the windows: message boxes by queued button, menus by an entry's text
class Driver : public QObject
{
public:
  std::deque<QMessageBox::StandardButton> answers;
  std::deque<QString> menu;
  QStringList texts;
  QStringList menuEntries;
  QStringList disabled;
  QStringList titles;
  int boxes = 0;

  Driver()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      m_timer.start();
      tick();
    });
    m_timer.start();
  }

  void clear()
  {
    answers.clear();
    menu.clear();
    texts.clear();
    menuEntries.clear();
    disabled.clear();
    titles.clear();
    boxes = 0;
  }

  bool saw(const QString& part) const { return texts.join("\n").contains(part); }

private:
  void tick()
  {
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      menuEntries.clear();
      disabled.clear();
      const QString wanted = menu.empty() ? QString() : menu.front();
      if (!menu.empty()) {
        menu.pop_front();
      }
      QAction* target = nullptr;
      const std::function<void(QMenu*, const QString&)> walk = [&](QMenu* m,
                                                                   const QString& prefix) {
        for (QAction* a : m->actions()) {
          if (a->isSeparator()) {
            continue;
          }
          const QString path = prefix + a->text().section('\t', 0, 0);
          menuEntries << path;
          if (!a->isEnabled()) {
            disabled << path;
          }
          if (path == wanted) {
            target = a;
          }
          if (a->menu()) {
            walk(a->menu(), path + "/");
          }
        }
      };
      walk(popup, {});
      popup->close();
      if (target) {
        target->trigger();
      }
      return;
    }
    QWidget* w = QApplication::activeModalWidget();
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      ++boxes;
      texts << box->text() << box->informativeText();
      titles << box->windowTitle();
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (!target) {
        target = box->button(QMessageBox::Cancel);
      }
      if (!target) {
        target = box->button(QMessageBox::Ok);
      }
      target->click();
    } else if (auto* d = dynamic_cast<FluentContentDialog*>(w)) {
      titles << d->windowTitle();
      d->accept();
    }
  }

  QTimer m_timer;
};

Driver* g_driver = nullptr;
int g_instances  = 0;

struct Rig
{
  Game game;
  alignas(16) char storage[64] = {};
  GameFeatures features;
  std::unique_ptr<Profile> profile;
  OrganizerCore core;
  std::unique_ptr<EditExecutablesDialog> dialog;
  Driver& driver;
  QString instance;

  Rig() : features(reinterpret_cast<PluginContainer*>(storage), nullptr), driver(*g_driver)
  {
    driver.clear();
    g_pickFile.clear();
    g_pickFolder.clear();
    g_java.clear();
    g_explored.clear();
    g_shortcuts.clear();
    g_shortcutExists = false;
    g_librariesChosen.reset();
    g_librariesShown.clear();
    kit::logLines().clear();

    instance = g_root + "/instance" + QString::number(++g_instances);
    Settings::instance().paths().setBase(instance);
    Settings::instance().setRemovedPluginExecutables({});
    QDir().mkpath(Settings::instance().paths().profiles());

    TestMod::collection().clear();
    TestMod::reindex();
    TestMod::add("Output");
    TestMod::add("Other output");
    auto separator         = TestMod::add("Group_separator");
    separator->m_separator = true;
    auto backup            = TestMod::add("Output_backup");
    backup->m_backup       = true;
    auto overwrite         = TestMod::add("Overwrite");
    overwrite->m_overwrite = true;
    auto foreign           = TestMod::add("DLC");
    foreign->m_foreign     = true;
    core.mods.names = {"Output", "Other output", "Group_separator", "Output_backup",
                       "Overwrite", "DLC", "Removed just now"};

    ExecutableForcedLoadSetting load("tool.exe", "forced.dll");
    load.withEnabled(false);
    game.forced = {load};

    profile       = makeProfile("Default");
    core.profile  = profile.get();
    core.game     = &game;
    core.features = &features;
    core.m_settings = &Settings::instance();

    Executable tool("Tool");
    tool.binaryInfo(QFileInfo(g_root + "/tools/tool.exe"));
    tool.workingDirectory(g_root + "/tools");
    tool.arguments("-x");
    core.executables.setExecutable(tool);
    Executable other("Other");
    other.binaryInfo(QFileInfo(g_root + "/tools/other.exe"));
    other.steamAppID("123");
    other.flags(Executable::UseApplicationIcon | Executable::Hide |
                Executable::ShowInToolbar);
    core.executables.setExecutable(other);
    Executable third("Third");
    core.executables.setExecutable(third);
  }

  QString profileFolder(const QString& name)
  {
    return Settings::instance().paths().profiles() + "/" + name;
  }

  std::unique_ptr<Profile> makeProfile(const QString& name)
  {
    kit::write(profileFolder(name) + "/modlist.txt", "+Output\r\n");
    return std::make_unique<Profile>(QDir(profileFolder(name)), &game, features);
  }

  // a setting of a profile as it is on disk
  QVariant stored(const QString& name, const QString& key)
  {
    if (name == "Default") {
      return profile->setting(key.section('/', 0, 0), key.section('/', 1));
    }
    QSettings s(profileFolder(name) + "/settings.ini", QSettings::IniFormat);
    return s.value(key);
  }

  void open(int selection = -1)
  {
    dialog = std::make_unique<EditExecutablesDialog>(core, selection);
    dialog->show();
    dialog->activateWindow();
    QApplication::processEvents();
  }

  template <class T>
  T* w(const char* name)
  {
    return dialog->findChild<T*>(name);
  }

  QListWidget* list() { return w<QListWidget>("list"); }

  QStringList titles()
  {
    QStringList result;
    for (int i = 0; i < list()->count(); ++i) {
      result << list()->item(i)->text();
    }
    return result;
  }

  void choose(const QString& title)
  {
    list()->setCurrentRow(titles().indexOf(title),
                          QItemSelectionModel::ClearAndSelect);
  }

  QString current()
  {
    const auto selected = list()->selectedItems();
    return selected.isEmpty() ? QString() : selected.first()->text();
  }

  QString text(const char* name) { return w<QLineEdit>(name)->text(); }
  void type(const char* name, const QString& value)
  {
    w<QLineEdit>(name)->setText(value);
  }
  bool checked(const char* name) { return w<QCheckBox>(name)->isChecked(); }
  void check(const char* name, bool on) { w<QCheckBox>(name)->setChecked(on); }
  QComboBox* mods() { return w<QComboBox>("mods"); }

  QPushButton* button(QDialogButtonBox::StandardButton b)
  {
    return w<QDialogButtonBox>("buttons")->button(b);
  }
  bool dirty() { return button(QDialogButtonBox::Apply)->isEnabled(); }
  void apply() { button(QDialogButtonBox::Apply)->click(); }

  QPushButton* labelled(const QString& label)
  {
    for (auto* b : dialog->findChildren<QPushButton*>()) {
      if (b->text() == label) {
        return b;
      }
    }
    return nullptr;
  }

  // an entry of the Add button's menu
  void add(const QString& entry)
  {
    auto* b = w<QPushButton>("executableAddButton");
    for (QAction* a : b->menu()->actions()) {
      if (a->text() == entry) {
        a->trigger();
      }
    }
  }

  const Executable& saved(const QString& title) { return core.executables.get(title); }

  QStringList savedTitles()
  {
    QStringList result;
    for (const auto& e : core.executables) {
      result << e.title();
    }
    return result;
  }
};

// ---- what is shown

void showing()
{
  Rig r;
  r.profile->storeSetting("custom_overwrites", "Tool", "Output");
  r.profile->storeSetting("custom_overwrites", "Other", "Gone mod");
  r.open();
  CHECK(r.titles() == QStringList({"Tool", "Other", "Third"}));
  CHECK(r.current() == "Tool");
  CHECK(r.text("title") == "Tool" && r.text("arguments") == "-x");
  CHECK(r.text("binary") == QDir::toNativeSeparators(g_root + "/tools/tool.exe"));
  CHECK(r.checked("createFilesInMod") && r.mods()->currentText() == "Output");
  CHECK(!r.checked("overwriteSteamAppID") && !r.w<QLineEdit>("steamAppID")->isEnabled());
  // only real mods can take new files
  QStringList offered;
  for (int i = 0; i < r.mods()->count(); ++i) {
    offered << r.mods()->itemText(i);
  }
  CHECK(offered == QStringList({"Output", "Other output"}));
  CHECK(!r.dirty());
  CHECK(r.list()->item(0)->data(FluentPanels::CaptionRole).toString() == "tool.exe");

  r.choose("Other");
  CHECK(r.checked("overwriteSteamAppID") && r.text("steamAppID") == "123");
  CHECK(r.checked("useApplicationIcon") && r.checked("hide"));
  // a mod that no longer exists keeps its name in the field
  CHECK(r.mods()->currentText() == "Gone mod");
  CHECK(r.list()->item(1)->data(FluentPanels::CaptionRole).toString() ==
        "other.exe · Hidden");
  r.choose("Third");
  CHECK(!r.checked("createFilesInMod") && !r.mods()->isEnabled());
  CHECK(r.list()->item(2)->data(FluentPanels::CaptionRole).toString() ==
        "No program file");
  // looking changes nothing
  CHECK(!r.dirty());

  r.open(2);
  CHECK(r.current() == "Third");

  // help, and its size kept to the screen
  for (auto* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->text() == "What can I add here?") {
      b->click();
    }
  }
  CHECK(r.driver.titles.contains("What can I add here?"));
  r.dialog->resize(5000, 4000);
  QTimer::singleShot(100, r.dialog.get(), [&] { r.dialog->reject(); });
  r.dialog->exec();
  CHECK(r.dialog->width() <= 1280);

  // no program at all
  Rig none;
  none.core.executables = ExecutablesList();
  none.open();
  CHECK(none.titles().isEmpty());
  CHECK(!none.w<QLineEdit>("title")->isEnabled());
  CHECK(!none.labelled("Duplicate")->isEnabled());
  CHECK(!none.labelled("Remove")->isEnabled());
  for (const char* b : {"up", "down", "remove", "configureLibraries"}) {
    none.w<QAbstractButton>(b)->setEnabled(true);
    none.w<QAbstractButton>(b)->click();
  }
  none.labelled("Duplicate")->setEnabled(true);
  none.labelled("Duplicate")->click();
  none.type("arguments", "x");
  CHECK(none.titles().isEmpty() && !none.dirty());
}

// ---- editing, applying and cancelling

void storing()
{
  Rig r;
  r.open();
  r.type("arguments", "-new");
  CHECK(r.dirty());
  r.type("workingDirectory", g_root + "/work");
  r.type("binary", g_root + "/tools/new.exe");
  r.check("overwriteSteamAppID", true);
  CHECK(r.w<QLineEdit>("steamAppID")->isEnabled());
  r.type("steamAppID", "489830");
  r.check("useApplicationIcon", true);
  r.check("hide", true);
  r.check("useVfsWhenDeployed", true);
  r.check("createFilesInMod", true);
  CHECK(r.mods()->isEnabled());
  r.mods()->setCurrentIndex(r.mods()->findText("Other output"));
  // nothing is stored until asked
  CHECK(r.saved("Tool").arguments() == "-x");
  CHECK(!r.stored("Default", "custom_overwrites/Tool").isValid());
  r.apply();
  CHECK(!r.dirty() && r.core.listsSet == 1);
  const Executable& tool = r.saved("Tool");
  CHECK(tool.arguments() == "-new" && tool.steamAppID() == "489830");
  CHECK(tool.binaryInfo().fileName() == "new.exe");
  CHECK(tool.workingDirectory() == g_root + "/work");
  CHECK(tool.usesOwnIcon() && tool.hide());
  CHECK(tool.flags() & Executable::UseVfsWhenDeployed);
  CHECK(r.stored("Default", "custom_overwrites/Tool") == "Other output");

  // switched off again: gone from the profile
  r.check("createFilesInMod", false);
  r.check("overwriteSteamAppID", false);
  r.check("useApplicationIcon", false);
  r.check("hide", false);
  r.check("useVfsWhenDeployed", false);
  r.button(QDialogButtonBox::Ok)->click();
  CHECK(r.dialog->result() == QDialog::Accepted);
  CHECK(!r.stored("Default", "custom_overwrites/Tool").isValid());
  CHECK(r.saved("Tool").steamAppID().isEmpty() && !r.saved("Tool").usesOwnIcon() &&
        !r.saved("Tool").hide() && !(r.saved("Tool").flags() & Executable::UseVfsWhenDeployed));
  // the other programs kept theirs
  CHECK(r.saved("Other").steamAppID() == "123" && r.saved("Other").isShownOnToolbar());

  // Cancel without changes asks nothing
  Rig c;
  c.open();
  c.button(QDialogButtonBox::Cancel)->click();
  CHECK(c.driver.boxes == 0 && !c.dialog->isVisible());
  // with changes: Cancel stays, Discard stores nothing, Save stores
  c.open();
  c.type("arguments", "changed");
  c.driver.answers = {QMessageBox::Cancel};
  c.button(QDialogButtonBox::Cancel)->click();
  CHECK(c.driver.saw("Save the changes to your programs?"));
  CHECK(c.dialog->isVisible() && c.core.listsSet == 0);
  c.driver.answers = {QMessageBox::Discard};
  c.dialog->close();
  CHECK(!c.dialog->isVisible() && c.core.listsSet == 0);
  CHECK(c.saved("Tool").arguments() == "-x");
  c.open();
  c.type("arguments", "changed");
  c.driver.answers = {QMessageBox::Save};
  QTest::keyClick(c.dialog.get(), Qt::Key_Escape);
  CHECK(!c.dialog->isVisible() && c.dialog->result() == QDialog::Accepted);
  CHECK(c.saved("Tool").arguments() == "changed");
  // Save that can't be done keeps the window open
  c.open();
  c.check("createFilesInMod", true);
  c.mods()->setEditText("");
  c.driver.clear();
  c.driver.answers = {QMessageBox::Save, QMessageBox::Ok};
  c.button(QDialogButtonBox::Cancel)->click();
  CHECK(c.driver.saw("Output mod is empty"));
  CHECK(c.dialog->isVisible() && c.dirty());
}

// ---- the mod for new files

void outputMods()
{
  Rig r;
  r.open();
  r.check("createFilesInMod", true);
  r.mods()->setEditText("");
  r.driver.answers = {QMessageBox::Ok};
  r.button(QDialogButtonBox::Ok)->click();
  CHECK(r.driver.saw("no mod is selected"));
  CHECK(r.dialog->isVisible() && r.core.listsSet == 0);
  r.mods()->setEditText("No such mod");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Ok};
  r.apply();
  CHECK(r.driver.saw("The mod \"No such mod\" assigned to \"Tool\" does not exist."));
  CHECK(r.core.listsSet == 0);

  // An editable combo box must not accept a separator, backup, DLC or
  // Overwrite just because that row also has a ModInfo index.
  CHECK(r.mods()->insertPolicy() == QComboBox::NoInsert);
  for (auto target : {"Group_separator", "Output_backup", "DLC", "Overwrite"}) {
    r.mods()->setEditText(target);
    r.driver.clear();
    r.driver.answers = {QMessageBox::Ok};
    r.apply();
    CHECK(r.driver.saw("Choose a mod from the list"));
    CHECK(r.core.listsSet == 0);
  }
  r.mods()->setEditText("Output");
  r.apply();
  CHECK(r.stored("Default", "custom_overwrites/Tool") == "Output");

  // a mod renamed or removed since it was assigned doesn't block other edits
  Rig s;
  s.profile->storeSetting("custom_overwrites", "Tool", "Gone mod");
  s.open();
  s.type("arguments", "other edit");
  s.driver.answers = {QMessageBox::Ok};
  s.apply();
  CHECK(s.driver.saw("no longer exists, so new files go to Overwrite again"));
  CHECK(s.core.listsSet == 1 && s.saved("Tool").arguments() == "other edit");
  CHECK(!s.stored("Default", "custom_overwrites/Tool").isValid());
  // the window shows what was stored, and the next change goes through
  CHECK(!s.checked("createFilesInMod") && !s.mods()->isEnabled());
  CHECK(!s.dirty());
  s.driver.clear();
  s.type("arguments", "one more");
  s.apply();
  CHECK(s.driver.boxes == 0);
  CHECK(s.core.listsSet == 2 && s.saved("Tool").arguments() == "one more");
}

// ---- renaming: every profile's settings follow

void renaming()
{
  Rig r;
  r.profile->storeSetting("custom_overwrites", "Tool", "Output");
  {
    auto second = r.makeProfile("Second");
    second->storeSetting("custom_overwrites", "Tool", "Other output");
    second->storeSetting("custom_overwrites", "Other", "Output");
    second->storeSetting("custom_overwrites", "Third", "Output");
    second->setForcedLibrariesEnabled("Tool", false);
    QList<ExecutableForcedLoadSetting> mine{
        ExecutableForcedLoadSetting("tool.exe", "mine.dll")};
    second->storeForcedLibraries("Tool", mine);
  }
  // a plugin's folder among the profiles
  kit::write(r.profileFolder("PluginData") + "/data.json", "{}");
  r.open();

  r.type("title", "  Renamed  ");
  CHECK(r.current() == "Renamed");
  CHECK(r.checked("createFilesInMod") && r.mods()->currentText() == "Output");
  // a title another program has is not taken
  r.type("title", "OTHER");
  CHECK(r.current() == "Renamed");
  // left empty or taken, the field goes back to the last good title
  r.type("title", "");
  CHECK(r.current() == "Renamed");
  emit r.w<QLineEdit>("title")->editingFinished();
  CHECK(r.text("title") == "Renamed");
  r.choose("Third");
  r.driver.answers = {};
  r.w<QAbstractButton>("remove")->click();
  CHECK(r.titles() == QStringList({"Renamed", "Other"}));
  r.apply();
  CHECK(r.savedTitles() == QStringList({"Renamed", "Other"}));
  CHECK(r.stored("Default", "custom_overwrites/Renamed") == "Output");
  CHECK(!r.stored("Default", "custom_overwrites/Tool").isValid());
  CHECK(r.stored("Second", "custom_overwrites/Renamed") == "Other output");
  CHECK(!r.stored("Second", "custom_overwrites/Tool").isValid());
  CHECK(r.stored("Second", "custom_overwrites/Other") == "Output");
  CHECK(!r.stored("Second", "custom_overwrites/Third").isValid());
  CHECK(r.stored("Second", "forced_libraries/Renamed/enabled").toBool() == false);
  {
    auto second = r.makeProfile("Second");
    const auto libraries = second->determineForcedLibraries("Renamed");
    CHECK(libraries.size() == 2 && libraries.at(1).library() == "mine.dll");
    CHECK(!second->setting("forced_libraries", "Tool/enabled").isValid());
  }
  CHECK(!QFileInfo::exists(r.profileFolder("PluginData") + "/modlist.txt"));
  CHECK(!QFileInfo::exists(r.profileFolder("PluginData") + "/settings.ini"));

  // two programs trade their names: each keeps its own
  Rig t;
  t.profile->storeSetting("custom_overwrites", "Tool", "Output");
  t.profile->storeSetting("custom_overwrites", "Other", "Other output");
  {
    auto second = t.makeProfile("Second");
    second->storeSetting("custom_overwrites", "Tool", "Output");
    second->storeSetting("custom_overwrites", "Other", "Other output");
  }
  t.open();
  t.type("title", "swap");
  t.choose("Other");
  t.type("title", "Tool");
  t.choose("swap");
  t.type("title", "Other");
  t.apply();
  CHECK(t.stored("Default", "custom_overwrites/Other") == "Output");
  CHECK(t.stored("Default", "custom_overwrites/Tool") == "Other output");
  CHECK(t.stored("Second", "custom_overwrites/Other") == "Output");
  CHECK(t.stored("Second", "custom_overwrites/Tool") == "Other output");
  CHECK(!t.stored("Second", "custom_overwrites/swap").isValid());
  // renamed and renamed back: left alone
  t.choose("Other");
  t.type("title", "Else");
  t.type("title", "Other");
  t.apply();
  CHECK(t.stored("Second", "custom_overwrites/Other") == "Output");
  // a new program's rename moves nothing of the others'
  t.add("Add empty");
  t.type("title", "Fresh");
  t.apply();
  CHECK(t.stored("Second", "custom_overwrites/Other") == "Output");
  // a profile that can't be read is left, with a note
  {
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(t.profileFolder("Second") + "/modlist.txt")
            .toStdWString()
            .c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    t.choose("Other");
    t.type("title", "Last");
    t.apply();
    ::CloseHandle(held);
    CHECK(t.stored("Default", "custom_overwrites/Last") == "Output");
    CHECK(t.stored("Second", "custom_overwrites/Other") == "Output");
    CHECK(kit::logHas("can't open profile"));
  }
}

// ---- adding, duplicating, removing and ordering

void adding()
{
  Rig r;
  r.profile->storeSetting("custom_overwrites", "Other", "Output");
  r.open();
  r.add("Add empty");
  CHECK(r.current() == "New Executable" && r.dirty());
  r.add("Add empty");
  CHECK(r.current() == "New Executable (1)");
  // picking its file names it
  g_pickFile = g_root + "/tools/LOOT.exe";
  r.w<QAbstractButton>("browseBinary")->click();
  CHECK(r.current() == "LOOT");
  CHECK(r.text("binary") == QDir::toNativeSeparators(g_root + "/tools/LOOT.exe"));
  // a program that has a title keeps it
  g_pickFile = g_root + "/tools/xEdit.exe";
  r.w<QAbstractButton>("browseBinary")->click();
  CHECK(r.current() == "LOOT" && r.text("binary").endsWith("xEdit.exe"));
  // cancelled
  g_pickFile.clear();
  r.w<QAbstractButton>("browseBinary")->click();
  r.add("Add from file...");
  CHECK(r.titles().size() == 5);
  g_pickFile = g_root + "/tools/xEdit.exe";
  r.add("Add from file...");
  CHECK(r.current() == "xEdit" && r.titles().size() == 6);
  r.add("Add from file...");
  CHECK(r.current() == "xEdit (1)");

  // the working folder
  r.w<QAbstractButton>("browseWorkingDirectory")->click();
  CHECK(r.text("workingDirectory").isEmpty());
  g_pickFolder = g_root + "/tools";
  r.w<QAbstractButton>("browseWorkingDirectory")->click();
  CHECK(r.text("workingDirectory") == g_root + "/tools");

  // a jar runs through Java
  g_java     = "C:\\Java\\javaw.exe";
  g_pickFile = g_root + "/tools/Wrye.jar";
  r.add("Add from file...");
  CHECK(r.current() == "Wrye");
  CHECK(r.text("binary") == g_java);
  CHECK(r.text("arguments") ==
        "-jar \"" + QDir::toNativeSeparators(g_root + "/tools/Wrye.jar") + "\"");
  CHECK(r.text("workingDirectory") == QDir::toNativeSeparators(g_root + "/tools"));
  CHECK(r.driver.boxes == 0);
  g_java.clear();
  r.driver.answers = {QMessageBox::Ok};
  g_pickFile       = g_root + "/tools/Other.jar";
  r.w<QAbstractButton>("browseBinary")->click();
  CHECK(r.driver.saw("Java is required") || r.driver.saw("needs Java"));
  CHECK(r.text("binary").isEmpty());

  // a copy works as the original does, without another toolbar button
  r.choose("Other");
  r.labelled("Duplicate")->click();
  CHECK(r.current() == "Other (1)");
  CHECK(r.checked("createFilesInMod") && r.mods()->currentText() == "Output");
  CHECK(r.text("steamAppID") == "123");
  r.apply();
  CHECK(r.stored("Default", "custom_overwrites/Other (1)") == "Output");
  CHECK(r.stored("Default", "custom_overwrites/Other") == "Output");
  CHECK(!r.saved("Other (1)").isShownOnToolbar() && r.saved("Other").isShownOnToolbar());
  r.choose("Third");
  r.add("Duplicate");
  CHECK(r.current() == "Third (1)");

  // a hundred of one name: no more
  for (int i = 0; i < 105; ++i) {
    r.add("Add empty");
  }
  const int count = r.list()->count();
  r.add("Add empty");
  CHECK(r.list()->count() == count);
}

void removing()
{
  Rig r;
  for (const char* f : {"third.exe", "tool.exe", "game.exe"}) {
    kit::write(g_root + "/game/" + f);   // only programs that are there are the game's
  }
  r.game.programs = {ExecutableInfo("Third", QFileInfo(g_root + "/game/third.exe")),
                     ExecutableInfo("Tool", QFileInfo(g_root + "/game/tool.exe"))};
  r.profile->storeSetting("custom_overwrites", "Tool", "Output");
  r.open();
  // removed, then cancelled: all stays
  r.choose("Tool");
  r.w<QAbstractButton>("remove")->click();
  CHECK(r.titles() == QStringList({"Other", "Third"}));
  CHECK(r.current() == "Other");
  r.driver.answers = {QMessageBox::Discard};
  r.button(QDialogButtonBox::Cancel)->click();
  CHECK(r.savedTitles() == QStringList({"Tool", "Other", "Third"}));
  CHECK(r.stored("Default", "custom_overwrites/Tool") == "Output");
  CHECK(Settings::instance().removedPluginExecutables().isEmpty());

  // the Delete key removes the selected one; the game's programs are remembered as removed
  r.open();
  r.choose("Third");
  r.list()->setFocus();
  QTest::keyClick(r.list(), Qt::Key_Delete);
  CHECK(r.titles() == QStringList({"Tool", "Other"}));
  CHECK(r.current() == "Other");   // the one before the last
  r.choose("Tool");
  r.labelled("Remove")->click();
  r.apply();
  CHECK(r.savedTitles() == QStringList({"Other"}));
  CHECK(!r.stored("Default", "custom_overwrites/Tool").isValid());
  QStringList removed = Settings::instance().removedPluginExecutables();
  removed.sort();
  CHECK(removed == QStringList({"Third", "Tool"}));
  // added again: forgotten
  r.add("Add empty");
  r.type("title", "third");
  r.apply();
  CHECK(Settings::instance().removedPluginExecutables() == QStringList({"Tool"}));
  // the last one removed leaves nothing selected
  r.choose("third");
  r.w<QAbstractButton>("remove")->click();
  r.w<QAbstractButton>("remove")->click();
  CHECK(r.titles().isEmpty() && !r.w<QLineEdit>("title")->isEnabled());
  // without a game plugin nothing about them is kept
  r.core.game = nullptr;
  Settings::instance().setRemovedPluginExecutables({"kept"});
  r.apply();
  CHECK(Settings::instance().removedPluginExecutables() == QStringList({"kept"}));

  // A plugin program discovered in an enabled mod's Root directory is
  // absent from the game directory. Removed programs still stay removed.
  Rig s;
  const QString game = s.game.gameDirectory().absolutePath();
  const QString mods = s.instance + "/mods";
  kit::write(mods + "/Active/Root/only-in-mod.exe");
  s.game.programs = {ExecutableInfo("Root tool", QFileInfo(game + "/only-in-mod.exe"))};
  s.core.executables.setRootModFilter([](const QString&) { return true; });
  CHECK(s.core.executables.addFromModRoots(&s.game, {}, mods));
  s.open();
  s.choose("Root tool");
  s.labelled("Remove")->click();
  s.apply();
  const auto skipped = Settings::instance().removedPluginExecutables();
  CHECK(skipped == QStringList({"Root tool"}));
  s.core.executables.setRootModFilter([](const QString&) { return true; });
  CHECK(!s.core.executables.addFromModRoots(&s.game, skipped, mods));
}

void restoring()
{
  Rig r;
  for (const char* f : {"third.exe", "tool.exe", "game.exe"}) {
    kit::write(g_root + "/game/" + f);   // only programs that are there are the game's
  }
  r.game.programs = {ExecutableInfo("Tool", QFileInfo(g_root + "/game/tool.exe")),
                     ExecutableInfo("Game", QFileInfo(g_root + "/game/game.exe"))};
  r.open();
  r.add("Restore the game's programs…");
  CHECK(r.driver.saw("Restore the game-provided executables?"));
  CHECK(r.titles().size() == 3 && !r.dirty());
  r.w<QAbstractButton>("down")->click();
  CHECK(r.titles() == QStringList({"Other", "Tool", "Third"}));
  r.driver.answers = {QMessageBox::Ok};
  r.add("Restore the game's programs…");
  CHECK(r.titles().mid(0, 3) == QStringList({"Other", "Tool (1)", "Third"}));
  CHECK(r.titles().contains("Game") && r.titles().contains("Tool (1)"));
  CHECK(r.dirty());
  r.choose("Tool");
  CHECK(r.text("binary") == QDir::toNativeSeparators(g_root + "/game/tool.exe"));
}

// the user's entry renamed by the restore keeps its output mod and libraries
void restoringKeepsSettings()
{
  Rig r;
  kit::write(g_root + "/game/tool.exe");
  r.game.programs = {ExecutableInfo("Tool", QFileInfo(g_root + "/game/tool.exe"))};
  r.profile->storeSetting("custom_overwrites", "Tool", "Output");
  r.profile->setForcedLibrariesEnabled("Tool", false);
  r.open();
  r.driver.answers = {QMessageBox::Ok};
  r.add("Restore the game's programs…");
  CHECK(r.titles().contains("Tool") && r.titles().contains("Tool (1)"));
  r.choose("Tool (1)");
  CHECK(r.checked("createFilesInMod") && r.mods()->currentText() == "Output");
  CHECK(!r.checked("forceLoadLibraries"));
  r.choose("Tool");
  CHECK(!r.checked("createFilesInMod"));
  CHECK(r.checked("forceLoadLibraries"));
  r.apply();
  CHECK(r.stored("Default", "custom_overwrites/Tool (1)") == "Output");
  CHECK(!r.stored("Default", "custom_overwrites/Tool").isValid());
  CHECK(!r.profile->forcedLibrariesEnabled("Tool (1)"));

  // an entry whose title differs from the game's only in capitals
  Rig c;
  c.game.programs = {ExecutableInfo("TOOL", QFileInfo(g_root + "/game/tool.exe"))};
  c.open();
  c.driver.answers = {QMessageBox::Ok};
  c.add("Restore the game's programs…");
  c.choose("TOOL");
  CHECK(c.text("title") == "TOOL" && c.checked("forceLoadLibraries"));
}

void ordering()
{
  Rig r;
  r.open();
  CHECK(!r.w<QAbstractButton>("up")->isEnabled() &&
        r.w<QAbstractButton>("down")->isEnabled());
  r.w<QAbstractButton>("down")->click();
  CHECK(r.titles() == QStringList({"Other", "Tool", "Third"}));
  CHECK(r.current() == "Tool" && r.dirty());
  r.w<QAbstractButton>("down")->click();
  CHECK(!r.w<QAbstractButton>("down")->isEnabled());
  r.w<QAbstractButton>("up")->click();
  r.w<QAbstractButton>("up")->click();
  CHECK(r.titles() == QStringList({"Tool", "Other", "Third"}));
  r.w<QAbstractButton>("up")->setEnabled(true);
  r.w<QAbstractButton>("up")->click();
  CHECK(r.titles() == QStringList({"Tool", "Other", "Third"}));
  // dragged to another place
  r.list()->model()->moveRow({}, 2, {}, 0);
  CHECK(r.titles() == QStringList({"Third", "Tool", "Other"}));
  r.apply();
  CHECK(r.savedTitles() == QStringList({"Third", "Tool", "Other"}));
  CHECK(r.saved("Other").steamAppID() == "123");
}

// ---- forced libraries

void libraries()
{
  Rig r;
  r.open();
  CHECK(r.checked("forceLoadLibraries"));   // on unless switched off
  r.w<QAbstractButton>("configureLibraries")->click();
  CHECK(!r.dirty());
  CHECK(g_librariesShown.size() == 1 && g_librariesShown.at(0).library() == "forced.dll");
  ExecutableForcedLoadSetting mine("tool.exe", "mine.dll");
  mine.withEnabled(true);
  g_librariesChosen = QList<ExecutableForcedLoadSetting>{mine};
  r.w<QAbstractButton>("configureLibraries")->click();
  CHECK(r.dirty());
  r.apply();
  auto libraries = r.profile->determineForcedLibraries("Tool");
  CHECK(libraries.size() == 2 && libraries.at(1).library() == "mine.dll" &&
        libraries.at(1).enabled());
  // switched off: stays off, its libraries kept
  r.check("forceLoadLibraries", false);
  CHECK(!r.w<QAbstractButton>("configureLibraries")->isEnabled());
  r.apply();
  CHECK(!r.profile->forcedLibrariesEnabled("Tool"));
  CHECK(r.profile->determineForcedLibraries("Tool").size() == 2);
  r.open();
  CHECK(!r.checked("forceLoadLibraries"));
}

// ---- the shortcut and the list's menu

void shortcutAndMenu()
{
  Rig r;
  kit::write(g_root + "/tools/tool.exe");
  r.open();
  QPushButton* shortcut = r.labelled("Desktop shortcut");
  CHECK(shortcut != nullptr && shortcut->isEnabled());
  shortcut->click();
  CHECK(g_shortcuts == QStringList({"Tool"}));
  CHECK(shortcut->text() == "Remove desktop shortcut");
  shortcut->click();
  CHECK(shortcut->text() == "Desktop shortcut");
  // a program not saved yet can't have one
  r.add("Add empty");
  CHECK(!shortcut->isEnabled());
  shortcut->setEnabled(true);
  shortcut->click();
  CHECK(g_shortcuts.size() == 2);

  r.dialog->hide();
  Rig n;
  kit::write(g_root + "/tools/tool.exe");
  n.open();
  const auto on = [&](const QString& title, const QString& choose = {}) {
    n.driver.menu = {choose};
    QPoint pos(5, n.list()->viewport()->height() - 3);
    if (!title.isEmpty()) {
      pos = n.list()->visualItemRect(n.list()->item(n.titles().indexOf(title))).center();
    }
    emit n.list()->customContextMenuRequested(pos);
    QTest::qWait(30);
  };
  on("");
  CHECK(n.driver.menuEntries == QStringList({"Add from file...", "Add empty",
                                              "Restore the game's programs…"}));
  on("", "Add empty");
  CHECK(n.titles().size() == 4);
  g_pickFile = g_root + "/tools/LOOT.exe";
  on("", "Add from file...");
  CHECK(n.titles().contains("LOOT"));
  on("Tool");
  CHECK(n.driver.disabled == QStringList({"Move up"}));
  on("Third");
  CHECK(n.driver.disabled.contains("Show in folder"));
  on("Tool", "Show in folder");
  CHECK(g_explored.size() == 1 && g_explored.value(0).endsWith("tool.exe"));
  QGuiApplication::clipboard()->clear();
  on("Tool", "Copy/Arguments");
  CHECK(QGuiApplication::clipboard()->text() == "-x");
  on("Tool", "Move down");
  CHECK(n.titles().indexOf("Tool") == 1);
  on("Tool", "Move up");
  CHECK(n.titles().indexOf("Tool") == 0);
  on("Tool", "Duplicate");
  CHECK(n.titles().contains("Tool (1)"));
  on("Tool (1)", "Remove");
  CHECK(!n.titles().contains("Tool (1)"));
  CHECK(n.savedTitles() == QStringList({"Tool", "Other", "Third"}));
}

// a title already taken, a row that no longer matches a program, a mod for a new
// program, the buttons with nothing selected and too many copies
void oddEntries()
{
  {
    Rig r;
    r.open();
    // typed into another's name: the program keeps its own
    r.type("title", "Other");
    r.type("arguments", "-kept");
    r.apply();
    CHECK(r.savedTitles() == QStringList({"Tool", "Other", "Third"}));
    CHECK(r.saved("Tool").arguments() == "-kept");
    // Another edit while the title field is empty cannot disconnect the
    // selected list item from its program.
    r.type("title", "   ");
    r.type("arguments", "-other");
    r.apply();
    CHECK(r.savedTitles() == QStringList({"Tool", "Other", "Third"}));
    CHECK(r.saved("Tool").arguments() == "-other");

    // a new program's files go to a mod
    g_pickFile = g_root + "/tools/added.exe";
    CHECK(QMetaObject::invokeMethod(r.dialog.get(), "on_add_clicked"));
    CHECK(r.current() == "added");
    r.check("createFilesInMod", true);
    r.mods()->setCurrentText("Other output");
    // and libraries of its own
    g_librariesChosen = QList<ExecutableForcedLoadSetting>{
        ExecutableForcedLoadSetting("added.exe", "own.dll")};
    r.check("forceLoadLibraries", true);
    r.w<QAbstractButton>("configureLibraries")->click();
    r.apply();
    CHECK(r.stored("Default", "custom_overwrites/added").toString() == "Other output");
  }
  {
    // a row whose name matches no program: nothing is done with it, and saving leaves
    // it out
    Rig r;
    r.open();
    r.choose("Third");
    r.list()->item(2)->setText("Nobody");
    QApplication::processEvents();
    CHECK(QMetaObject::invokeMethod(r.dialog.get(), "on_remove_clicked"));
    CHECK(r.titles().contains("Nobody"));
    CHECK(kit::logHas("trying to remove entry but nothing is selected", false));
    r.driver.menu = {"Duplicate"};
    emit r.list()->customContextMenuRequested(
        r.list()->visualItemRect(r.list()->item(2)).center());
    QTest::qWait(60);
    CHECK(r.driver.menuEntries.isEmpty() && r.titles().size() == 3);
    r.driver.menu.clear();
    r.choose("Tool");
    r.choose("Nobody");
    CHECK(!r.w<QLineEdit>("title")->isEnabled());
    r.choose("Tool");
    CHECK(QMetaObject::invokeMethod(r.dialog.get(), "on_down_clicked"));
    r.apply();
    CHECK(kit::logHas("executable 'Nobody' not found", false));
    CHECK(!r.savedTitles().contains("Nobody"));
  }
  {
    // nothing selected: moving does nothing
    Rig r;
    r.open();
    r.list()->clearSelection();
    r.list()->setCurrentItem(nullptr);
    CHECK(QMetaObject::invokeMethod(r.dialog.get(), "on_up_clicked"));
    CHECK(r.titles() == QStringList({"Tool", "Other", "Third"}) && !r.dirty());
  }
  {
    // no name left for another copy: none is made
    Rig r;
    for (int i = 1; i < 100; ++i) {
      r.core.executables.setExecutable(Executable(QString("Tool (%1)").arg(i)));
    }
    r.open();
    r.choose("Tool");
    const auto count = r.titles().size();
    r.labelled("Duplicate")->click();
    CHECK(r.titles().size() == count && !r.dirty());
    CHECK(kit::logHas("ran out of executable titles", false));
    r.choose("Other");
    const auto originalBinary = r.text("binary");
    g_pickFile = g_root + "/elsewhere/Tool.exe";
    r.add("Add from file...");
    CHECK(r.titles().size() == count && !r.dirty());
    CHECK(r.current() == "Other" && r.text("binary") == originalBinary);
  }
  // a heading for a group that isn't there, or without a column to put it in
  addExecutableGroupHeading(nullptr, "x", {}, "icon");
  QGroupBox bare("Bare");
  addExecutableGroupHeading(&bare, "x", {}, "icon");
  CHECK(bare.findChild<QLabel*>("icon") == nullptr);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("editexecutables_test");
  g_root = kit::scratch("editexecutables");
  MOBase::TutorialManager::init(QString(), nullptr);
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  Driver driver;
  g_driver = &driver;

  const std::pair<const char*, void (*)()> parts[] = {
      {"showing", showing},     {"storing", storing},     {"outputMods", outputMods},
      {"renaming", renaming},   {"adding", adding},       {"removing", removing},
      {"restoring", restoring}, {"restoringKeepsSettings", restoringKeepsSettings},
      {"ordering", ordering},   {"libraries", libraries},
      {"shortcutAndMenu", shortcutAndMenu}, {"oddEntries", oddEntries}};
  const QByteArray only = qgetenv("MO2R_EE_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  TestMod::collection().clear();
  TestMod::reindex();
  return kit::finish("editexecutables_test");
}

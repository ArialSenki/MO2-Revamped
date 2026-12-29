// MO2 Revamped: tests for profilesdialog.cpp (not shipped), the Profiles window: which folders
// it lists, and what creating, duplicating, renaming, deleting and its switches do to the
// profile folders. The profiles are real (profile.cpp on a temporary instance, the real
// Settings); the game, its features, the mods and the core are made here. profilesdialog.cpp is
// part of this source: the Recycle Bin, Explorer, the list of running programs, the shortcuts and
// the saves window are stand-ins. The questions and the name window are answered by a timer.
// Build and run: coverage.ps1 -Only organizer -OnlyTests profilesdialog_test
#include "profile.h"

#include "bsainvalidation.h"
#include "eldenringsavesettings.h"
#include "envmodule.h"
#include "envshortcut.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "game_features.h"
#include "instancemanager.h"
#include "menuutils.h"
#include "profilehost.h"
#include "profileinputdialog.h"
#include "report.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "test_fakes.h"
#include "test_modinfo.h"
#include "testkit.h"
#include "testlog.h"

#include <dataarchives.h>
#include <filesystemutilities.h>
#include <questionboxmemory.h>
#include <tutorabledialog.h>
#include <tutorialmanager.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <deque>
#include <typeindex>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- the core: only what the window asks of it, and what it tells it

#define ORGANIZERCORE_H

class OrganizerCore : public QObject
{
public:
  OrganizerCore(GameFeatures& f, IPluginGame* g) : m_features(f), m_game(g) {}

  GameFeatures& gameFeatures() { return m_features; }
  IPluginGame* managedGame() const { return m_game; }

  void profileCreated(Profile* p) { events << "created " + p->name(); }
  void profileRenamed(Profile*, const QString& o, const QString& n)
  {
    events << "renamed " + o + " " + n;
  }
  void profileRemoved(const QString& n) { events << "removed " + n; }

  QStringList events;

private:
  GameFeatures& m_features;
  IPluginGame* m_game;
};

// ---- the window that copies and moves saves

#define TRANSFERSAVESDIALOG_H

namespace
{
QStringList g_transfers;
}

class TransferSavesDialog : public QDialog
{
public:
  TransferSavesDialog(const Profile& profile, const IPluginGame*, QWidget*)
  {
    g_transfers << profile.name();
  }
  int exec() override { return 0; }
};

// ---- what settings.cpp and the window ask of the rest of the program

namespace
{
bool g_hasInstance = false;
env::ProfileShortcuts g_links;
QStringList g_linkCalls;
}  // namespace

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

Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable)
{
  Q_UNUSED(profileName);
}

std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  if (!g_hasInstance) {
    return {};
  }
  return std::make_unique<Instance>("C:/nowhere", false);
}

#include "global_instance_settings.inc"

namespace env
{
ProfileShortcuts renameProfileInShortcuts(const Instance&, const QString& oldName,
                                          const QString& newName)
{
  g_linkCalls << oldName + " " + newName;
  return g_links;
}
}  // namespace env

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

bool ModInfo::isReservedDeviceName(const QString& name)
{
  return name.compare("con", Qt::CaseInsensitive) == 0;
}

// ---- the Fluent prompt (only "What is a profile?" here)

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent), m_body(new QVBoxLayout(this)), m_text(nullptr), m_buttons(nullptr)
{
  setObjectName(objectName);
  setWindowTitle(title);
  Q_UNUSED(text);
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

// ---- the stand-ins for the shell and the running programs

namespace
{
enum class Bin
{
  Takes,     // goes to the Recycle Bin
  NoBin,     // Windows answers with an error and leaves it
  Aborted,   // the user stopped Windows' own question
  Kept       // no error, still there
};
Bin g_bin = Bin::Takes;
struct Removal
{
  QStringList paths;
  bool recycle;
};
std::vector<Removal> g_removals;
QStringList g_explored;
QStringList g_running;
}  // namespace

MOShared::ShellRemoveResult testShellRemove(const QStringList& paths, bool recycle,
                                            QWidget*)
{
  g_removals.push_back({paths, recycle});
  MOShared::ShellRemoveResult r;
  if (g_bin == Bin::Takes) {
    for (const QString& p : paths) {
      QDir(p).removeRecursively();
    }
    return r;
  }
  r.remaining = paths;
  r.error     = g_bin == Bin::NoBin ? 120 : 0;
  r.aborted   = g_bin == Bin::Aborted;
  if (g_bin == Bin::Aborted) {
    r.error = 1223;
  }
  return r;
}

namespace env
{
std::vector<Process> testRunningProcesses()
{
  std::vector<Process> result;
  DWORD pid = 100;
  for (const QString& name : g_running) {
    result.emplace_back(pid++, 4, name);
  }
  return result;
}
}  // namespace env

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

#define shellRemove testShellRemove
#define getRunningProcesses testRunningProcesses
#define shell testshell
#include "profilesdialog.cpp"
#undef shell
#undef getRunningProcesses
#undef shellRemove

// ---- the profile host (profile.cpp's saves and INI files)

namespace
{
class Host : public IProfileHost
{
public:
  QStringList removed;

  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList& paths) override
  {
    for (const QString& p : paths) {
      removed << p;
      if (QFileInfo(p).isDir()) {
        QDir(p).removeRecursively();
      } else {
        QFile::remove(p);
      }
    }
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

// ---- the game features

static std::map<std::type_index, std::shared_ptr<MOBase::GameFeature>> g_featureMap;
// a game plugin that fails when asked
static bool g_featuresThrow = false;

GameFeatures::GameFeatures(PluginContainer* plugins, IPluginHost*)
    : m_pluginContainer(*plugins)
{}

GameFeatures::~GameFeatures() {}

std::shared_ptr<MOBase::GameFeature> GameFeatures::gameFeature(const std::type_info& info) const
{
  if (g_featuresThrow) {
    throw std::runtime_error("the game plugin failed");
  }
  const auto iter = g_featureMap.find(std::type_index(info));
  return iter == g_featureMap.end() ? nullptr : iter->second;
}

namespace
{
class Invalidation : public BSAInvalidation
{
public:
  QStringList calls;
  bool fail = false;
  bool isInvalidationBSA(const QString&) override { return false; }
  void deactivate(IProfile*) override { act("off"); }
  void activate(IProfile*) override { act("on"); }
  bool prepareProfile(IProfile*) override { return true; }

private:
  void act(const QString& what)
  {
    if (fail) {
      throw std::runtime_error("the archive is in use");
    }
    calls << what;
  }
};

class Archives : public DataArchives
{
public:
  QStringList vanillaArchives() const override { return {}; }
  QStringList archives(const IProfile*) const override { return {}; }
  void addArchive(IProfile*, int, const QString&) override {}
  void removeArchive(IProfile*, const QString&) override {}
};

class Saves : public LocalSavegames
{
public:
  MappingType mappings(const QDir&) const override { return {}; }
  bool prepareProfile(IProfile*) override { return true; }
};

class Game : public uitest::FakeGame
{
public:
  QString m_short = "skyrimse";
  QStringList m_ini = {"Skyrim.ini"};
  bool failInit = false;
  mutable std::vector<int> inits;

  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameShortName() const override { return m_short; }
  QString binaryName() const override { return "SkyrimSE.exe"; }
  QStringList iniFiles() const override { return m_ini; }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override { return {}; }
  void initializeProfile(const QDir& directory, ProfileSettings settings) const override
  {
    inits.push_back(static_cast<int>(settings));
    if (failInit) {
      throw std::runtime_error("the game plugin can't set this profile up");
    }
    if (settings & CONFIGURATION) {
      for (const QString& file : m_ini) {
        if (!QFileInfo::exists(directory.filePath(file))) {
          kit::write(directory.filePath(file), "[General]\n");
        }
      }
    }
  }
};

QString g_root;

QString profilesDir()
{
  return Settings::instance().paths().profiles();
}

QString at(const QString& relative)
{
  return profilesDir() + "/" + relative;
}

void makeProfile(const QString& name, const QStringList& lines = {"+Alpha", "-Beta"})
{
  kit::write(at(name) + "/modlist.txt", lines.join("\r\n").toUtf8() + "\r\n");
}

// every file under a folder with its content, to check nothing changed
QMap<QString, QByteArray> snapshot(const QString& folder)
{
  QMap<QString, QByteArray> result;
  QDirIterator it(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QString path = it.next();
    result[QDir(folder).relativeFilePath(path)] = kit::read(path);
  }
  return result;
}

// ---- answers the windows: message boxes by queued button, the name window by queued name

class Driver : public QObject
{
public:
  // for message boxes, in order; none left: No, or else the default button
  std::deque<QMessageBox::StandardButton> answers;
  // for the name window: the name typed, then accepted; a null string cancels
  std::deque<QString> names;
  bool preferDefaults = false;
  // accept the name even when the window's button is off
  bool force = false;
  QStringList texts;
  QStringList details;
  QStringList titles;
  // set by the name window as it was shown
  bool acceptWasEnabled = false;
  QString initialName;
  // what to do with the next menu: the text of the entry to choose ("" closes it)
  std::deque<QString> menu;
  QStringList menuTexts;
  QStringList disabled;
  int closed = 0;

  Driver()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    m_timer.start();
  }

  void clear()
  {
    answers.clear();
    names.clear();
    texts.clear();
    details.clear();
    titles.clear();
    menu.clear();
    menuTexts.clear();
    disabled.clear();
    force = false;
    preferDefaults = false;
  }

  bool saw(const QString& part) const
  {
    for (const QString& t : texts + details) {
      if (t.contains(part)) {
        return true;
      }
    }
    return false;
  }

private:
  void tick()
  {
    // a new timer, so the windows an entry of a menu opens are answered while it runs
    m_timer.start();
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      menuTexts.clear();
      disabled.clear();
      QAction* target     = nullptr;
      const QString wanted = menu.empty() ? QString() : menu.front();
      if (!menu.empty()) {
        menu.pop_front();
      }
      for (QAction* a : popup->actions()) {
        if (a->isSeparator() || !a->isVisible()) {
          continue;
        }
        const QString text = a->text().section('\t', 0, 0);
        menuTexts << text;
        if (!a->isEnabled()) {
          disabled << text;
        }
        if (!wanted.isEmpty() && text == wanted) {
          target = a;
        }
      }
      if (target) {
        popup->setActiveAction(target);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(popup, &enter);
      } else {
        popup->close();
      }
      return;
    }
    QWidget* w = QApplication::activeModalWidget();
    if (!w) {
      return;
    }
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      ++closed;
      texts << box->text();
      details << box->informativeText();
      titles << box->windowTitle();
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (!target) {
        target = box->button(QMessageBox::No);
      }
      if (!target) {
        target = box->defaultButton();
      }
      if (!target && !box->buttons().isEmpty()) {
        target = box->buttons().first();
      }
      target->click();
    } else if (auto* input = qobject_cast<ProfileInputDialog*>(w)) {
      ++closed;
      auto* edit = input->findChild<QLineEdit*>("nameEdit");
      auto* accept = input->findChild<QPushButton*>("profileAcceptButton");
      initialName  = edit->text();
      const QString name = names.empty() ? QString() : names.front();
      if (!names.empty()) {
        names.pop_front();
      }
      if (name.isNull()) {
        input->reject();
        return;
      }
      edit->setText(name);
      acceptWasEnabled = accept->isEnabled();
      if (preferDefaults) {
        input->findChild<QCheckBox*>("defaultSettingsBox")->setChecked(true);
      }
      if (accept->isEnabled()) {
        accept->click();
      } else if (force) {
        input->accept();
      } else {
        input->reject();
      }
    } else if (auto* dialog = qobject_cast<QDialog*>(w)) {
      ++closed;
      titles << dialog->windowTitle();
      const auto buttons = dialog->findChildren<QPushButton*>();
      for (QPushButton* b : buttons) {
        if (b->text() == "Close") {
          b->click();
          return;
        }
      }
      dialog->reject();
    }
  }

  QTimer m_timer;
};

Driver* g_driver = nullptr;

// the settings files Qt writes a moment later are on disk
void settle()
{
  QTest::qWait(100);
}

struct Rig
{
  Game game;
  std::shared_ptr<Invalidation> invalidation = std::make_shared<Invalidation>();
  alignas(16) char storage[64]               = {};
  GameFeatures features;
  std::unique_ptr<OrganizerCore> core;
  std::unique_ptr<ProfilesDialog> dialog;
  // one for the whole program: two of them would answer each other's windows
  Driver& driver;

  Rig() : features(reinterpret_cast<PluginContainer*>(storage), nullptr), driver(*g_driver)
  {
    driver.clear();
    // a fresh instance
    QDir(profilesDir()).removeRecursively();
    QDir().mkpath(profilesDir());
    g_bin = Bin::Takes;
    g_removals.clear();
    g_explored.clear();
    g_running.clear();
    g_transfers.clear();
    g_hasInstance = false;
    g_links       = {};
    g_linkCalls.clear();
    g_host.removed.clear();
    kit::logLines().clear();
    g_featureMap.clear();
    g_featureMap[typeid(BSAInvalidation)] = invalidation;
    g_featureMap[typeid(DataArchives)]    = std::make_shared<Archives>();
    g_featureMap[typeid(LocalSavegames)]  = std::make_shared<Saves>();
    Settings::instance().setProfileLocalSaves(false);
    Settings::instance().setProfileLocalInis(false);
    Settings::instance().setProfileArchiveInvalidation(false);
  }

  // "Main" (in use), "Other" and "Third", with mods Alpha and Beta
  void standard()
  {
    makeProfile("Main");
    makeProfile("Other", {"+Alpha", "+Beta"});
    makeProfile("Third", {"-Alpha", "-Beta"});
  }

  void open(const QString& active = "Main")
  {
    dialog.reset();
    core = std::make_unique<OrganizerCore>(features, &game);
    dialog = std::make_unique<ProfilesDialog>(active, *core);
  }

  QListWidget* list() { return dialog->findChild<QListWidget*>("profilesList"); }

  QStringList names()
  {
    QStringList result;
    for (int i = 0; i < list()->count(); ++i) {
      result << list()->item(i)->text();
    }
    return result;
  }

  QListWidgetItem* item(const QString& name)
  {
    for (int i = 0; i < list()->count(); ++i) {
      if (list()->item(i)->text() == name) {
        return list()->item(i);
      }
    }
    return nullptr;
  }

  void choose(const QString& name) { list()->setCurrentItem(item(name)); }

  QString current()
  {
    return list()->currentItem() ? list()->currentItem()->text() : QString();
  }

  QString caption(const QString& name)
  {
    return item(name)->data(FluentPanels::CaptionRole).toString();
  }

  QAbstractButton* button(const char* name)
  {
    return dialog->findChild<QAbstractButton*>(name);
  }

  void press(const char* name) { button(name)->click(); }

  QCheckBox* box(const char* name) { return dialog->findChild<QCheckBox*>(name); }

  // the values of the details rows
  QStringList values()
  {
    QStringList result;
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
      if (auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
        result << e->fullText();
      }
    }
    return result;
  }
};

// ---- what is listed

void listing()
{
  Rig r;
  r.standard();
  // a plugin's folder, and a folder with saves but no mod list: not profiles
  kit::write(at("SomePlugin/data.json"), "{}");
  kit::write(at("Backup/saves/old.ess"), "save");
  const auto before = snapshot(profilesDir());

  r.open("main");   // the name in the settings differs in case
  CHECK(r.names() == QStringList({"Main", "Other", "Third"}));
  CHECK(r.current() == "Main");
  CHECK(r.caption("Main") == "In use · 1 of 2 mods");
  CHECK(r.caption("Other") == "2 of 2 mods");
  CHECK(r.caption("Third") == "0 of 2 mods");
  CHECK(r.values().contains("1 of 2 mods enabled"));
  CHECK(r.values().contains(QDir::toNativeSeparators(at("Main"))));
  // the profile in use can't be renamed, deleted or "used"
  CHECK(!r.button("renameButton")->isEnabled());
  CHECK(!r.button("removeProfileButton")->isEnabled());
  CHECK(!r.button("select")->isEnabled());
  CHECK(r.button("select")->text() == "Current profile");
  CHECK(r.button("copyProfileButton")->isEnabled());

  r.choose("Other");
  CHECK(r.button("renameButton")->isEnabled());
  CHECK(r.button("removeProfileButton")->isEnabled());
  CHECK(r.button("select")->isEnabled());
  CHECK(r.values().contains("2 of 2 mods enabled"));

  // looking at the profiles writes nothing into any of them
  QTest::qWait(300);
  r.dialog.reset();
  CHECK(snapshot(profilesDir()) == before);
  CHECK(r.game.inits.empty());

  // the profile in use is listed even with its mod list gone
  r.open("Backup");
  CHECK(r.names().contains("Backup"));
  CHECK(r.current() == "Backup");
  CHECK(!QFileInfo::exists(at("Backup/modlist.txt")));

  // an active profile that isn't there: nothing is in use
  r.open("Gone");
  CHECK(r.names() == QStringList({"Main", "Other", "Third"}));
  CHECK(!r.caption("Main").contains("In use"));

  // when a profile was last used: today, yesterday, longer ago
  Rig w;
  const auto used = [](const QString& name, const QDateTime& when) {
    makeProfile(name);
    QSettings s(at(name) + "/settings.ini", QSettings::IniFormat);
    s.setValue("LastUsed", when);
  };
  const QDateTime now(QDate::currentDate(), QTime(0, 5));
  used("A today", now);
  used("B yesterday", now.addDays(-1));
  used("C old", now.addDays(-40));
  w.open("A today");
  const QLocale locale;
  CHECK(w.values().contains("Today at " + locale.toString(now.time(), QLocale::ShortFormat)));
  w.choose("B yesterday");
  CHECK(w.values().contains("Yesterday at " + locale.toString(now.time(), QLocale::ShortFormat)));
  w.choose("C old");
  CHECK(w.values().contains(locale.toString(now.date().addDays(-40), QLocale::ShortFormat)));
}

// ---- using a profile

void selecting()
{
  Rig r;
  r.standard();
  r.open();
  r.choose("Main");
  r.press("select");
  CHECK(!r.dialog->selectedProfile().has_value());

  r.choose("Other");
  QTimer::singleShot(0, r.dialog.get(), [&] { r.press("select"); });
  r.dialog->exec();
  CHECK(r.dialog->selectedProfile() == std::optional<QString>("Other"));
  CHECK(!r.dialog->activeProfileChanged());
  CHECK(!r.dialog->failed());

  // Close chooses nothing
  r.open();
  r.choose("Third");
  QTimer::singleShot(0, r.dialog.get(), [&] { r.press("close"); });
  r.dialog->exec();
  CHECK(!r.dialog->selectedProfile().has_value());

  // double click on the profile in use does nothing, on another one chooses it
  r.open();
  emit r.list()->itemActivated(r.list()->currentItem());
  CHECK(!r.dialog->selectedProfile().has_value());
  r.choose("Third");
  emit r.list()->itemActivated(r.list()->currentItem());
  CHECK(r.dialog->selectedProfile() == std::optional<QString>("Third"));

  // help
  r.driver.clear();
  r.press("instanceHelpButton");
  CHECK(r.driver.titles.contains("What is a profile?"));

  // the folder
  r.choose("Other");
  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Open the profile folder") {
      b->click();
    }
  }
  CHECK(g_explored.size() == 1 && g_explored.value(0) == QDir(at("Other")).absolutePath());
}

// ---- new profiles

void creating()
{
  Rig r;
  r.standard();
  r.open();

  r.driver.names = {"Fresh"};
  r.press("addProfileButton");
  CHECK(QFileInfo::exists(at("Fresh/modlist.txt")));
  CHECK(r.names() == QStringList({"Fresh", "Main", "Other", "Third"}));
  CHECK(r.current() == "Fresh");
  CHECK(r.core->events == QStringList({"created Fresh"}));
  CHECK(!r.dialog->failed());
  CHECK(!(r.game.inits.back() & IPluginGame::PREFER_DEFAULTS));

  r.driver.names          = {"Default settings"};
  r.driver.preferDefaults = true;
  r.press("addProfileButton");
  CHECK(r.game.inits.back() & IPluginGame::PREFER_DEFAULTS);
  r.driver.clear();

  // cancelled
  r.core->events.clear();
  settle();
  const auto before = snapshot(profilesDir());
  r.driver.names = {QString()};
  r.press("addProfileButton");
  CHECK(r.core->events.isEmpty());

  // a name that is taken, whatever its case
  r.driver.names = {"OTHER"};
  r.press("addProfileButton");
  CHECK(r.driver.saw("That name is already in use"));
  CHECK(snapshot(profilesDir()) == before);

  // a name Windows can't use: the window's button stays off
  r.driver.clear();
  r.driver.names = {"con"};
  r.press("addProfileButton");
  CHECK(!r.driver.acceptWasEnabled);
  CHECK(r.core->events.isEmpty());

  // a folder of that name that isn't a profile: it is left alone and the error is said
  kit::write(at("SomePlugin/data.json"), "{}");
  r.driver.clear();
  r.driver.names = {"SomePlugin"};
  r.press("addProfileButton");
  CHECK(r.driver.saw("The profile couldn't be created"));
  CHECK(r.dialog->failed());
  CHECK(snapshot(at("SomePlugin")).keys() == QStringList({"data.json"}));
  CHECK(!r.names().contains("SomePlugin"));
  CHECK(r.core->events.isEmpty());

  // the game plugin fails: no half-made folder stays
  r.driver.clear();
  r.game.failInit = true;
  r.driver.names  = {"Broken"};
  r.press("addProfileButton");
  CHECK(r.driver.saw("The profile couldn't be created"));
  CHECK(!QFileInfo::exists(at("Broken")));
  CHECK(!r.names().contains("Broken"));

  // the first profile of an instance
  Rig empty;
  empty.open("");
  CHECK(empty.list()->count() == 0);
  CHECK(!empty.button("removeProfileButton")->isEnabled());
  CHECK(!empty.button("select")->isEnabled());
  CHECK(!empty.button("copyProfileButton")->isEnabled());
  empty.dialog->show();
  empty.driver.names = {"Default"};
  empty.press("addProfileButton");
  CHECK(empty.names() == QStringList({"Default"}));
}

// ---- duplicating

void copying()
{
  Rig r;
  r.standard();
  kit::write(at("Other/saves/one.ess"), "save one");
  kit::write(at("Other/Skyrim.ini"), "[Display]\nfov=90\n");
  {
    QSettings s(at("Other/settings.ini"), QSettings::IniFormat);
    s.setValue("LocalSaves", true);
    s.setValue("LastUsed", QDateTime::currentDateTime());
  }
  r.open();
  r.choose("Other");
  const auto source = snapshot(at("Other"));

  r.driver.names = {"Copy"};
  r.press("copyProfileButton");
  CHECK(r.driver.initialName.isEmpty());
  CHECK(kit::read(at("Copy/saves/one.ess")) == "save one");
  CHECK(kit::read(at("Copy/Skyrim.ini")) == "[Display]\nfov=90\n");
  CHECK(r.current() == "Copy");
  CHECK(r.core->events == QStringList({"created Copy"}));
  CHECK(r.box("localSavesBox")->isChecked());
  CHECK(snapshot(at("Other")) == source);
  CHECK(r.driver.texts.isEmpty());

  // cancelled, and names that are taken or can't be used
  r.choose("Other");
  r.core->events.clear();
  settle();
  const auto before = snapshot(profilesDir());
  r.driver.names = {QString()};
  r.press("copyProfileButton");
  r.driver.names = {"third"};
  r.press("copyProfileButton");
  CHECK(r.driver.saw("That name is already in use"));
  r.driver.names = {".."};
  r.driver.force = true;
  r.press("copyProfileButton");
  CHECK(r.driver.saw("Invalid profile name"));
  r.driver.clear();
  CHECK(r.core->events.isEmpty());
  CHECK(snapshot(profilesDir()) == before);

  // a folder of that name that the list doesn't show (no mod list in it): the copy must not
  // "succeed" by handing out that folder, which holds none of this profile's files
  kit::write(at("Old backup/saves/keep.ess"), "old save");
  r.open();
  r.choose("Other");
  r.driver.clear();
  r.driver.names = {"old backup"};
  r.press("copyProfileButton");
  CHECK(r.driver.saw("already in use"));
  CHECK(r.core->events.isEmpty());
  CHECK(!r.names().contains("old backup"));
  CHECK(snapshot(at("Old backup")).keys() == QStringList({"saves/keep.ess"}));
  // the same for a file in the way
  kit::write(at("A file"), "x");
  r.driver.clear();
  r.driver.names = {"A file"};
  r.press("copyProfileButton");
  CHECK(r.driver.saw("already in use"));
  CHECK(r.core->events.isEmpty());

  // a save another program holds can't be copied: the window says the copy is incomplete
  {
    r.choose("Other");
    r.driver.clear();
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(at("Other/saves/one.ess")).toStdWString().c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    r.driver.names = {"Partial"};
    r.press("copyProfileButton");
    CHECK(r.driver.saw("The copy is incomplete"));
    ::CloseHandle(held);
    CHECK(!QFileInfo::exists(at("Partial/saves/one.ess")));
    CHECK(QFileInfo::exists(at("Partial/modlist.txt")));
  }

  // a profiles folder that can't take the copy: said, nothing listed
  r.driver.clear();
  r.core->events.clear();
  r.game.failInit = true;
  r.driver.names  = {"Fails"};
  r.press("copyProfileButton");
  CHECK(r.driver.saw("The profile couldn't be copied"));
  CHECK(r.dialog->failed());
  CHECK(!r.names().contains("Fails"));
  CHECK(r.core->events.isEmpty());
  CHECK(snapshot(at("Other")) == source);
}

// ---- deleting

void removing()
{
  Rig r;
  r.standard();
  kit::write(at("Other/saves/one.ess"), "save one");
  r.open();
  r.choose("Other");

  // No
  r.driver.answers = {QMessageBox::No};
  r.press("removeProfileButton");
  CHECK(r.driver.saw("Remove profile \"Other\"?"));
  CHECK(r.driver.saw("including any profile-specific save games"));
  CHECK(g_removals.empty());
  CHECK(QFileInfo::exists(at("Other/saves/one.ess")));
  CHECK(r.core->events.isEmpty());

  // yes: only that folder, to the Recycle Bin
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes};
  r.press("removeProfileButton");
  CHECK(g_removals.size() == 1);
  CHECK(g_removals.back().recycle);
  CHECK(g_removals.back().paths == QStringList({QDir(at("Other")).absolutePath()}));
  CHECK(!QFileInfo::exists(at("Other")));
  CHECK(QFileInfo::exists(at("Main/modlist.txt")));
  CHECK(QFileInfo::exists(at("Third/modlist.txt")));
  CHECK(r.names() == QStringList({"Main", "Third"}));
  CHECK(r.core->events == QStringList({"removed Other"}));

  // no Recycle Bin: asked again; No keeps it and its row comes back
  r.choose("Third");
  r.core->events.clear();
  g_bin = Bin::NoBin;
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::No};
  r.press("removeProfileButton");
  CHECK(r.driver.saw("could not be moved to the Recycle Bin"));
  CHECK(QFileInfo::exists(at("Third/modlist.txt")));
  CHECK(r.names() == QStringList({"Main", "Third"}));
  CHECK(r.current() == "Third");
  CHECK(r.core->events.isEmpty());

  // the user stopped Windows: kept, and permanent deletion isn't offered
  g_bin = Bin::Aborted;
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::Yes};
  r.press("removeProfileButton");
  CHECK(!r.driver.saw("could not be moved to the Recycle Bin"));
  CHECK(QFileInfo::exists(at("Third/modlist.txt")));
  CHECK(r.current() == "Third");
  CHECK(r.core->events.isEmpty());

  // still there without an error (a skipped file): kept
  g_bin = Bin::Kept;
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::Yes};
  r.press("removeProfileButton");
  CHECK(!r.driver.saw("could not be moved to the Recycle Bin"));
  CHECK(QFileInfo::exists(at("Third/modlist.txt")));
  CHECK(r.current() == "Third");
  CHECK(r.core->events.isEmpty());

  // permanent deletion accepted, but a file is held: kept
  g_bin = Bin::NoBin;
  {
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(at("Third/modlist.txt")).toStdWString().c_str(),
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    r.driver.clear();
    r.driver.answers = {QMessageBox::Yes, QMessageBox::Yes};
    r.press("removeProfileButton");
    ::CloseHandle(held);
    CHECK(QFileInfo::exists(at("Third/modlist.txt")));
    CHECK(r.names().contains("Third"));
    CHECK(r.core->events.isEmpty());
    CHECK(kit::logHas("regular delete failed too"));
  }

  // permanent deletion accepted
  r.choose("Third");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::Yes};
  r.press("removeProfileButton");
  CHECK(!QFileInfo::exists(at("Third")));
  CHECK(r.names() == QStringList({"Main"}));
  CHECK(r.core->events == QStringList({"removed Third"}));

  // the profile in use stays, with its button, its key and its menu off
  r.driver.clear();
  g_removals.clear();
  r.choose("Main");
  r.dialog->show();
  r.dialog->activateWindow();
  r.list()->setFocus();
  QTest::keyClick(r.list(), Qt::Key_Delete);
  CHECK(g_removals.empty() && r.driver.texts.isEmpty());
  CHECK(QFileInfo::exists(at("Main/modlist.txt")));
}

void keys()
{
  Rig r;
  r.standard();
  r.open();
  r.dialog->show();
  r.dialog->activateWindow();
  QApplication::processEvents();
  r.choose("Other");
  r.list()->setFocus();

  const auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
    // the keys go to the active window, and offscreen leaves none once a question or
    // a name prompt closes; Windows gives it back to this one by itself
    if (QGuiApplication::platformName() == "offscreen") {
      r.dialog->activateWindow();
      CHECK(QTest::qWaitForWindowActive(r.dialog.get()));
      r.list()->setFocus();
    }
    QTest::keyClick(r.list(), key, modifiers);
    QTest::qWait(50);
  };

  r.driver.answers = {QMessageBox::No};
  press(Qt::Key_Delete);
  CHECK(r.driver.saw("Remove profile \"Other\"?"));
  CHECK(QFileInfo::exists(at("Other")));

  r.driver.clear();
  r.driver.names = {"Renamed by key"};
  press(Qt::Key_F2);
  CHECK(QFileInfo::exists(at("Renamed by key/modlist.txt")));

  r.driver.names = {"Copied by key"};
  press(Qt::Key_D, Qt::ControlModifier);
  CHECK(QFileInfo::exists(at("Copied by key/modlist.txt")));

  r.driver.names = {"New by key"};
  press(Qt::Key_N, Qt::ControlModifier);
  CHECK(QFileInfo::exists(at("New by key/modlist.txt")));
}

// ---- profiles that can't be read

void broken()
{
  Rig r;
  r.standard();
  makeProfile("Damaged");
  // a mod list another program holds: the profile can't be read
  const auto hold = [](const QString& name) {
    return ::CreateFileW(
        QDir::toNativeSeparators(at(name + "/modlist.txt")).toStdWString().c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  };
  HANDLE held = hold("Damaged");
  r.open();
  CHECK(r.driver.saw("The profile can't be read"));
  CHECK(r.names().contains("Damaged"));
  CHECK(r.caption("Damaged") == "Can't be read");
  r.choose("Damaged");
  CHECK(r.values().contains("This profile can't be read"));
  CHECK(!r.button("copyProfileButton")->isEnabled());
  CHECK(!r.button("renameButton")->isEnabled());
  CHECK(!r.button("select")->isEnabled());
  CHECK(!r.box("localSavesBox")->isEnabled());
  CHECK(!r.box("localIniFilesBox")->isEnabled());
  CHECK(!r.box("invalidationBox")->isEnabled());
  CHECK(!r.button("transferButton")->isEnabled());
  CHECK(r.button("removeProfileButton")->isEnabled());
  // its folder can still be opened
  g_explored.clear();
  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Open the profile folder") {
      b->click();
    }
  }
  CHECK(g_explored == QStringList({at("Damaged")}));
  ::CloseHandle(held);

  // deleting it asks twice; No the second time keeps it
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::No};
  r.press("removeProfileButton");
  CHECK(r.driver.saw("This profile appears to be broken."));
  CHECK(r.driver.saw(at("Damaged")));
  CHECK(g_removals.empty());
  CHECK(r.names().contains("Damaged"));

  r.choose("Damaged");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Yes, QMessageBox::Yes};
  r.press("removeProfileButton");
  CHECK(g_removals.size() == 1 && g_removals.back().paths == QStringList({at("Damaged")}));
  CHECK(!QFileInfo::exists(at("Damaged")));
  CHECK(r.core->events == QStringList({"removed Damaged"}));
  CHECK(QFileInfo::exists(at("Other/modlist.txt")));

  // the profile in use, unreadable: it is not deleted
  Rig u;
  u.standard();
  held = hold("Main");
  u.open();
  ::CloseHandle(held);
  u.choose("Main");
  CHECK(!u.button("removeProfileButton")->isEnabled());
  // even if asked through the menu or a stale button
  u.button("removeProfileButton")->setEnabled(true);
  u.driver.clear();
  u.driver.answers = {QMessageBox::Ok};
  u.press("removeProfileButton");
  CHECK(u.driver.saw("This profile is currently active"));
  CHECK(g_removals.empty());
  CHECK(QFileInfo::exists(at("Main/modlist.txt")));
}

// ---- renaming

void renaming()
{
  Rig r;
  r.standard();
  kit::write(at("Other/saves/one.ess"), "save one");
  r.open();
  r.choose("Other");

  // cancelled, then the same name: nothing happens
  r.driver.names = {QString()};
  r.press("renameButton");
  CHECK(r.driver.initialName == "Other");
  r.driver.names = {"Other"};
  r.press("renameButton");
  CHECK(r.core->events.isEmpty() && r.driver.texts.isEmpty());

  // taken, or unusable
  r.driver.names = {"THIRD"};
  r.press("renameButton");
  CHECK(r.driver.saw("That name is already in use"));
  r.driver.names = {".."};
  r.driver.force = true;
  r.press("renameButton");
  CHECK(r.driver.saw("Invalid profile name"));
  r.driver.clear();
  CHECK(r.core->events.isEmpty());

  // a folder that isn't listed is in the way: nothing is mixed
  kit::write(at("SomePlugin/data.json"), "{}");
  const auto before = snapshot(profilesDir());
  r.driver.names = {"SomePlugin"};
  r.press("renameButton");
  CHECK(r.driver.saw("The profile was not renamed"));
  CHECK(snapshot(profilesDir()) == before);
  CHECK(r.core->events.isEmpty());
  CHECK(r.current() == "Other");

  // the folder moves with its files
  r.driver.clear();
  r.driver.names = {"Zulu"};
  r.press("renameButton");
  CHECK(!QFileInfo::exists(at("Other")));
  CHECK(kit::read(at("Zulu/saves/one.ess")) == "save one");
  CHECK(r.names() == QStringList({"Main", "Third", "Zulu"}));
  CHECK(r.current() == "Zulu");
  CHECK(r.values().contains(QDir::toNativeSeparators(QDir(at("Zulu")).absolutePath())));
  CHECK(r.core->events == QStringList({"renamed Other Zulu"}));
  CHECK(g_linkCalls.isEmpty());   // no instance, no shortcuts

  // only the case
  r.driver.names = {"zulu"};
  r.press("renameButton");
  CHECK(QDir(profilesDir()).entryList(QDir::Dirs).contains("zulu"));
  CHECK(r.current() == "zulu");

  // shortcuts that start the old name are reported
  g_hasInstance   = true;
  g_links.updated = {"C:/a.lnk"};
  g_links.failed  = {"C:/b.lnk"};
  g_links.unsure  = {"C:/c.lnk"};
  r.driver.clear();
  r.driver.names = {"Linked"};
  r.press("renameButton");
  CHECK(g_linkCalls == QStringList({"zulu Linked"}));
  CHECK(r.driver.saw("Shortcuts to this profile"));
  CHECK(r.driver.saw("C:/a.lnk"));
  CHECK(r.driver.saw("C:/b.lnk"));
  CHECK(r.driver.saw("C:/c.lnk"));
  // none to report: no window
  g_links = {};
  r.driver.clear();
  r.driver.names = {"Unlinked"};
  r.press("renameButton");
  CHECK(r.driver.texts.isEmpty());

  // the profile in use is refused even when the button were on
  r.choose("Main");
  r.button("renameButton")->setEnabled(true);
  r.driver.clear();
  r.press("renameButton");
  CHECK(r.driver.saw("This profile is currently active"));
  CHECK(QFileInfo::exists(at("Main/modlist.txt")));
}

// ---- Elden Ring: the saves follow their own tool, and the game must be closed

void eldenRing()
{
  Rig r;
  r.game.m_short = "eldenring";
  r.standard();
  r.open();
  CHECK(r.box("localSavesBox")->isHidden());
  CHECK(r.button("transferButton")->isHidden());
  CHECK(r.values().contains("Chosen in Tools > Save isolation"));
  r.choose("Other");

  g_running = {"explorer.exe", "SKYRIMSE.EXE"};
  r.driver.clear();
  r.press("removeProfileButton");
  CHECK(r.driver.saw("The game is running"));
  CHECK(g_removals.empty());
  r.driver.clear();
  r.press("renameButton");
  CHECK(r.driver.saw("The game is running"));
  CHECK(QFileInfo::exists(at("Other/modlist.txt")));

  g_running = {"explorer.exe"};
  r.driver.clear();
  r.driver.answers = {QMessageBox::No};
  r.press("removeProfileButton");
  CHECK(r.driver.saw("named save profiles"));

  // no transfer window, whatever calls it
  r.button("transferButton")->setEnabled(true);
  r.press("transferButton");
  CHECK(g_transfers.isEmpty());

  // the menu has no entry for it
  r.driver.menu = {""};
  r.dialog->show();
  emit r.list()->customContextMenuRequested(
      r.list()->visualItemRect(r.item("Other")).center());
  CHECK(r.driver.menuTexts.contains("Rename…"));
  CHECK(!r.driver.menuTexts.contains("Transfer saves…"));
}

// ---- the switches

void switches()
{
  Rig r;
  r.standard();
  r.open();
  r.choose("Other");
  CHECK(!r.box("localSavesBox")->isChecked());
  CHECK(!r.button("transferButton")->isEnabled());

  // saves of its own
  r.box("localSavesBox")->setChecked(true);
  CHECK(QFileInfo(at("Other/saves")).isDir());
  CHECK(r.button("transferButton")->isEnabled());
  CHECK(!r.dialog->activeProfileChanged());
  r.press("transferButton");
  CHECK(g_transfers == QStringList({"Other"}));

  // looking at another profile and back doesn't touch the saves
  kit::write(at("Other/saves/one.ess"), "save one");
  r.choose("Third");
  CHECK(!r.box("localSavesBox")->isChecked());
  CHECK(!QFileInfo::exists(at("Third/saves")));
  r.choose("Other");
  CHECK(r.box("localSavesBox")->isChecked());
  CHECK(g_host.removed.isEmpty());

  // off, cancelled: the switch goes back and the saves stay
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QDialogButtonBox::Cancel);
  r.box("localSavesBox")->setChecked(false);
  CHECK(r.box("localSavesBox")->isChecked());
  CHECK(kit::read(at("Other/saves/one.ess")) == "save one");
  CHECK(r.button("transferButton")->isEnabled());
  // off, keeping them
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QDialogButtonBox::No);
  r.box("localSavesBox")->setChecked(false);
  CHECK(!r.box("localSavesBox")->isChecked());
  CHECK(kit::read(at("Other/saves/one.ess")) == "save one");
  CHECK(!r.button("transferButton")->isEnabled());
  // on again, off deleting them: only this profile's
  kit::write(at("Third/saves/keep.ess"), "keep");
  r.box("localSavesBox")->setChecked(true);
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QDialogButtonBox::Yes);
  r.box("localSavesBox")->setChecked(false);
  CHECK(g_host.removed == QStringList({QDir(at("Other")).absoluteFilePath("saves")}));
  CHECK(QFileInfo::exists(at("Third/saves/keep.ess")));

  // Failure in a game plugin cannot leave a switch on or escape a Qt slot.
  r.game.failInit = true;
  r.driver.clear();
  r.box("localIniFilesBox")->setChecked(true);
  CHECK(!r.box("localIniFilesBox")->isChecked());
  CHECK(r.driver.saw("game settings couldn't be changed"));
  CHECK(!r.dialog->activeProfileChanged());
  r.game.failInit = false;

  // INI files of its own
  r.box("localIniFilesBox")->setChecked(true);
  CHECK(QFileInfo::exists(at("Other/Skyrim.ini")));
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QDialogButtonBox::Cancel);
  r.box("localIniFilesBox")->setChecked(false);
  CHECK(r.box("localIniFilesBox")->isChecked());
  CHECK(QFileInfo::exists(at("Other/Skyrim.ini")));
  QuestionBoxMemory::setWindowMemory("deleteINIQuery", QDialogButtonBox::No);
  r.box("localIniFilesBox")->setChecked(false);
  CHECK(!r.box("localIniFilesBox")->isChecked());
  CHECK(QFileInfo::exists(at("Other/Skyrim.ini")));

  // archive invalidation
  r.box("invalidationBox")->setChecked(true);
  r.box("invalidationBox")->setChecked(false);
  CHECK(r.invalidation->calls == QStringList({"on", "off"}));
  r.invalidation->fail = true;
  r.driver.clear();
  r.box("invalidationBox")->setChecked(true);
  CHECK(r.driver.saw("Archive invalidation couldn't be changed"));
  CHECK(!r.box("invalidationBox")->isChecked());
  r.invalidation->fail = false;
  CHECK(!r.dialog->activeProfileChanged());

  // on the profile in use, the main window is told to read it again
  r.choose("Main");
  r.box("invalidationBox")->setChecked(true);
  CHECK(r.dialog->activeProfileChanged());
  r.open();
  r.box("localIniFilesBox")->setChecked(true);
  CHECK(r.dialog->activeProfileChanged());
  r.open();
  QuestionBoxMemory::setWindowMemory("deleteSavesQuery", QDialogButtonBox::No);
  r.box("localSavesBox")->setChecked(true);
  CHECK(r.dialog->activeProfileChanged());

  // options that can't be read: said, and no switch or command is left to act on the profile
  Rig failing;
  failing.standard();
  failing.open();
  g_featuresThrow = true;
  failing.driver.clear();
  failing.choose("Other");
  g_featuresThrow = false;
  CHECK(failing.driver.saw("This profile's options can't be read"));
  CHECK(!failing.button("select")->isEnabled());
  for (const char* name : {"localSavesBox", "localIniFilesBox", "invalidationBox"}) {
    CHECK(!failing.box(name)->isEnabled() && !failing.box(name)->isChecked());
  }
  for (const char* name :
       {"transferButton", "copyProfileButton", "removeProfileButton", "renameButton"}) {
    CHECK(!failing.button(name)->isEnabled());
  }

  // with no profile selected, nothing acts, whatever calls it
  Rig none;
  none.open("");
  for (const char* name : {"transferButton", "copyProfileButton", "removeProfileButton",
                           "renameButton", "select"}) {
    none.button(name)->setEnabled(true);
    none.press(name);
  }
  none.box("localSavesBox")->setChecked(true);
  none.box("localIniFilesBox")->setChecked(true);
  none.box("invalidationBox")->setChecked(true);
  CHECK(none.driver.texts.isEmpty() && g_removals.empty() && g_transfers.isEmpty());
  CHECK(QDir(profilesDir()).isEmpty());
  CHECK(!none.dialog->selectedProfile().has_value());

  // switches a game has no use for are hidden
  Rig plain;
  plain.game.m_ini = {};
  g_featureMap.clear();
  plain.standard();
  plain.open();
  CHECK(plain.box("localSavesBox")->isHidden());
  CHECK(plain.box("localIniFilesBox")->isHidden());
  CHECK(plain.box("invalidationBox")->isHidden());
  CHECK(plain.button("transferButton")->isHidden());
}

// ---- the list's menu

void listMenu()
{
  Rig r;
  r.standard();
  r.open();
  r.dialog->show();
  QApplication::processEvents();
  auto at_ = [&](const QString& name) {
    return r.list()->visualItemRect(r.item(name)).center();
  };

  // the empty part of the list
  r.driver.menu = {"Open profiles folder"};
  emit r.list()->customContextMenuRequested(QPoint(10, r.list()->viewport()->height() - 5));
  QTest::qWait(50);
  CHECK(r.driver.menuTexts == QStringList({"New profile…", "Open profiles folder"}));
  CHECK(g_explored == QStringList({profilesDir()}));
  r.driver.menu  = {"New profile…"};
  r.driver.names = {"From menu"};
  emit r.list()->customContextMenuRequested(QPoint(10, r.list()->viewport()->height() - 5));
  QTest::qWait(50);
  CHECK(QFileInfo::exists(at("From menu/modlist.txt")));

  // on the profile in use, the actions its buttons refuse are off
  r.driver.menu = {""};
  emit r.list()->customContextMenuRequested(at_("Main"));
  CHECK(r.driver.disabled.contains("Use this profile"));
  CHECK(r.driver.disabled.contains("Rename…"));
  CHECK(r.driver.disabled.contains("Delete profile…"));
  CHECK(!r.driver.disabled.contains("Duplicate…"));

  // the menu acts on the profile that was clicked
  r.driver.clear();
  r.driver.menu    = {"Delete profile…"};
  r.driver.answers = {QMessageBox::Yes};
  r.choose("Main");
  emit r.list()->customContextMenuRequested(at_("Third"));
  QTest::qWait(50);
  CHECK(!QFileInfo::exists(at("Third")));
  CHECK(QFileInfo::exists(at("Main/modlist.txt")));
  CHECK(QFileInfo::exists(at("Other/modlist.txt")));

  r.driver.menu  = {"Duplicate…"};
  r.driver.names = {"Menu copy"};
  emit r.list()->customContextMenuRequested(at_("Other"));
  QTest::qWait(50);
  CHECK(QFileInfo::exists(at("Menu copy/modlist.txt")));

  g_explored.clear();
  r.driver.menu = {"Open folder"};
  emit r.list()->customContextMenuRequested(at_("Other"));
  QTest::qWait(50);
  CHECK(g_explored == QStringList({QDir(at("Other")).absolutePath()}));

  r.driver.menu = {"Use this profile"};
  emit r.list()->customContextMenuRequested(at_("Other"));
  QTest::qWait(50);
  CHECK(r.dialog->selectedProfile() == std::optional<QString>("Other"));
}

// a prompt's Cancel is styled as its No, and a name that only settles on a second pass
// is given settled
void namesAndPrompts()
{
  QMessageBox prompt(QMessageBox::Warning, "t", "x",
                     QMessageBox::Ok | QMessageBox::Cancel);
  styleProfilePrompt(prompt, QMessageBox::Ok);
  CHECK(prompt.button(QMessageBox::Cancel)->objectName() == "profileCancelButton");
  CHECK(prompt.button(QMessageBox::Ok)->objectName() == "profilePromptConfirmButton");

  ProfileInputDialog input(nullptr);
  input.findChild<QLineEdit*>("nameEdit")->setText("Test.?");
  CHECK(input.getName() == "Test");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("profilesdialog_test");
  g_root = kit::scratch("profilesdialog");
  MOBase::TutorialManager::init(QString(), nullptr);   // the window is a tutorable one
  Driver driver;
  g_driver = &driver;
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  QDir().mkpath(settings.paths().profiles());
  TestMod::add("Alpha");
  TestMod::add("Beta");
  {
    // not counted with the mods
    auto separator           = TestMod::add("Group_separator");
    separator->m_separator   = true;
    separator->m_regular     = false;
    separator->m_canEnable   = false;
  }

  const std::pair<const char*, void (*)()> parts[] = {
      {"listing", listing},     {"selecting", selecting}, {"creating", creating},
      {"copying", copying},     {"removing", removing},   {"keys", keys},
      {"broken", broken},       {"renaming", renaming},   {"eldenRing", eldenRing},
      {"switches", switches},   {"listMenu", listMenu},
      {"namesAndPrompts", namesAndPrompts}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }
  TestMod::collection().clear();
  TestMod::reindex();
  return kit::finish("profilesdialog_test");
}

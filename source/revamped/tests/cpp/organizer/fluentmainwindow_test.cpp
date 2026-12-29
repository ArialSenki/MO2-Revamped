// MO2 Revamped: tests for the main window's Fluent layer (fluentmainwindow.cpp) (not
// shipped): the window's edge and its "more" button, the Run button's states while a
// program starts, the command bar (More and its shortcut, Endorse, the glyphs and labels),
// the menu of instances to switch to, the tool plugins' glyphs and the notifications' icon.
// fluentmainwindow.cpp is part of this source, with stand-ins for the main window, the
// core, the settings, the instances, their windows, the lock and the header
// (fixtures\fluentmainwindow: the form's controls). coverage.ps1 runs it on
// a private desktop (the icon glyphs need Windows' fonts): nothing reaches the user's
// screen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentmainwindow_test
#include "testkit.h"

#include "fluenticons.h"
#include "fluentmotion.h"
#include "shared/util.h"
#include "ui_mainwindow.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QFontDatabase>
#include <QMainWindow>
#include <QMenu>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <boost/signals2.hpp>

#include <map>
#include <memory>
#include <optional>

// ---- stand-ins for the program --------------------------------------------------------

#define MAINWINDOW_H
#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED
#define ENV_ENV_H
#define FLUENTDASHBOARD_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define MODORGANIZER_INSTANCEMANAGERDIALOG_INCLUDED
#define ORGANIZERCORE_H
#define SETTINGS_H
#define MODORGANIZER_UILOCKER_INCLUDED

#ifdef interface
#undef interface
#endif

namespace env
{
bool runningUnderWine()
{
  return false;
}
}  // namespace env

class InterfaceSettings
{
public:
  QString level = "off";
  QString animationLevel() const { return level; }
};

class GeometrySettings
{
public:
  bool applied = false;
  bool fluentToolbarApplied() const { return applied; }
  void setFluentToolbarApplied(bool b) { applied = b; }
};

class Settings
{
public:
  InterfaceSettings m_interface;
  GeometrySettings m_geometry;
  InterfaceSettings& interface() { return m_interface; }
  GeometrySettings& geometry() { return m_geometry; }
  static inline Settings* current = nullptr;
  static Settings* maybeInstance() { return current; }
};

class GlobalSettings
{
public:
  // section/identifier
  static inline std::map<QString, QString> values;
  static QString instanceValue(const QString& section, const QString& identifier)
  {
    return values[section + "/" + identifier];
  }
};

class OrganizerCore
{
public:
  Settings m_settings;
  boost::signals2::signal<bool(const QString&)> aboutToRun;
  Settings& settings() { return m_settings; }
  boost::signals2::connection onAboutToRun(std::function<bool(const QString&)> f)
  {
    return aboutToRun.connect(f);
  }
};

class PluginContainer
{};

struct FakeInstance
{
  QString game;
  QString name;
  bool active = false;
  bool plugin = true;
};
std::map<QString, FakeInstance> g_instances;

class Instance
{
public:
  Instance(QString dir, bool portable) : m_dir(std::move(dir)), m_portable(portable) {}
  bool readFromIni()
  {
    m_read = true;
    return true;
  }
  QString gameName() const { return m_read ? g_instances[m_dir].game : QString(); }
  QString displayName() const { return g_instances[m_dir].name; }
  QString instanceIdentifier() const { return "id:" + m_dir; }
  bool isActive() const { return g_instances[m_dir].active; }
  QString dir() const { return m_dir; }
  bool portable() const { return m_portable; }

private:
  QString m_dir;
  bool m_portable;
  bool m_read = false;
};

class InstanceManager
{
public:
  std::vector<QString> global, portable;
  // "dir|portable" of each instance made current
  QStringList made;
  static InstanceManager& singleton()
  {
    static InstanceManager manager;
    return manager;
  }
  std::vector<QString> globalInstancePaths() const { return global; }
  std::vector<QString> portableInstancePaths() const { return portable; }
  const void* gamePluginForDirectory(const QString& dir, const PluginContainer&) const
  {
    return g_instances[dir].plugin ? this : nullptr;
  }
  void setCurrentInstance(const Instance& i)
  {
    made << i.dir() + (i.portable() ? "|portable" : "|global");
  }
};

class InstanceManagerDialog
{
public:
  static inline bool answer = false;
  static inline QStringList asked;
  static bool confirmSwitch(QWidget*, const Instance& to)
  {
    asked << to.displayName();
    return answer;
  }
};

class CreateInstanceDialog
{
public:
  static inline int shown      = 0;
  static inline QWidget* owner = nullptr;
  static inline Settings* with = nullptr;
  CreateInstanceDialog(const PluginContainer&, Settings* s, QWidget* parent)
  {
    owner = parent;
    with  = s;
  }
  void exec() { ++shown; }
};

class FluentDashboard : public QObject
{
public:
  Ui::MainWindow* ui;
  FluentDashboard(Ui::MainWindow* form, OrganizerCore&, QObject* parent)
      : QObject(parent), ui(form)
  {}
};

class UILocker
{
public:
  bool isLocked = false;
  static UILocker& instance()
  {
    static UILocker locker;
    return locker;
  }
  bool locked() const { return isLocked; }
};

static int g_exitAsked   = 0;
static bool g_exitAnswer = false;
static ExitFlags g_exitFlags;
bool ExitModOrganizer(ExitFlags e)
{
  ++g_exitAsked;
  g_exitFlags = e;
  return g_exitAnswer;
}

class MainWindow : public QMainWindow
{
  Q_DECLARE_TR_FUNCTIONS(MainWindow)

public:
  enum class RunState
  {
    Idle,
    Mounting,
    Starting,
    Running
  };

  Ui::MainWindow* ui;
  OrganizerCore m_OrganizerCore;
  PluginContainer m_PluginContainer;
  QToolButton* m_moreActionsButton   = nullptr;
  FluentDashboard* m_fluentDashboard = nullptr;
  QAction* m_fluentOverflowAction    = nullptr;
  QAction* m_endorseBarAction        = nullptr;
  RunState m_runState                = RunState::Idle;
  boost::signals2::scoped_connection m_aboutToRunConnection;

  // what the rest of the window was asked
  int endorsed       = 0;
  int endorseChecks  = 0;
  int manageAsked    = 0;
  int listMenus      = 0;
  QSize toolbarSize;
  std::optional<Qt::ToolButtonStyle> toolbarStyle;
  int toolbarSets = 0;

  explicit MainWindow(Ui::MainWindow* form) : ui(form) {}

  static bool usesFluentMica();
  void setupFluentLayout();
  void updateMoreActionsMenu();
  void setRunState(RunState state);
  void waitForRunningProcess();
  void applyFluentToolbarDefaults(const QSize& iconSize);
  void setupFluentCommandBar();
  void fillInstanceSwitchMenu(QMenu* menu);
  void applyFluentActionIcons();
  static QIcon fluentToolIcon(const QString& name);
  QIcon fluentNotificationIcon(std::size_t count) const;

  void setToolbarSize(const QSize& s)
  {
    toolbarSize = s;
    ++toolbarSets;
  }
  void setToolbarButtonStyle(Qt::ToolButtonStyle s) { toolbarStyle = s; }
  void actionEndorseMO() { ++endorsed; }
  void toggleRevampedEndorseState() { ++endorseChecks; }
  void on_actionChange_Game_triggered() { ++manageAsked; }
  // like MO2's: it empties and fills itself each time it opens
  QMenu* createModListOptionsMenu()
  {
    ++listMenus;
    auto* menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, menu, [menu] {
      menu->clear();
      menu->addAction("Enable all");
    });
    return menu;
  }
  QMenu* openFolderMenu()
  {
    auto* menu = new QMenu(this);
    menu->addAction("Game folder");
    return menu;
  }
};

#include "fluentmainwindow.cpp"

namespace
{
void pump()
{
  for (int i = 0; i < 3; ++i) {
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
}

// a main window as far as fluentmainwindow.cpp knows it
struct Window
{
  Ui::MainWindow ui;
  MainWindow w{&ui};
  QWidget* central = new QWidget;

  explicit Window(bool helpMenu = true)
  {
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(11, 6, 12, 7);
    w.setCentralWidget(central);
    ui.centralWidget      = central;
    ui.layoutWidget       = new QWidget(central);
    ui.horizontalLayout_6 = new QHBoxLayout(ui.layoutWidget);
    ui.horizontalLayout_6->addWidget(new QPushButton("before"));
    ui.listOptionsBtn = new QPushButton("gear");
    ui.openFolderMenu = new QPushButton("folder");
    ui.horizontalLayout_6->addWidget(ui.listOptionsBtn);
    ui.horizontalLayout_6->addWidget(ui.openFolderMenu);
    centralLayout->addWidget(ui.layoutWidget);

    ui.startButton = new QToolButton(central);
    ui.startButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ui.startButton->setIconSize(QSize(20, 20));
    centralLayout->addWidget(ui.startButton);

    ui.toolBar = new QToolBar(&w);
    ui.toolBar->setIconSize(QSize(32, 32));
    ui.toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    w.addToolBar(ui.toolBar);
    auto action = [this](const char* text) {
      auto* a = new QAction(text, &w);
      ui.toolBar->addAction(a);
      return a;
    };
    ui.actionChange_Game        = action("Instances");
    ui.actionInstallMod         = action("Install");
    ui.actionNexus              = action("Nexus");
    ui.actionModPage            = action("Mod pages");
    ui.actionAdd_Profile        = action("Profiles");
    ui.action_Refresh           = action("Refresh");
    ui.actionModify_Executables = action("Executables");
    ui.actionTool               = action("Tools");
    ui.actionSettings           = action("Settings");
    ui.actionEndorseMO          = action("Endorse MO");
    ui.actionNotifications      = action("Notifications");
    ui.actionUpdate             = action("Update");
    ui.actionHelp               = action("Help");
    ui.actionNexus->setMenu(new QMenu(&w));
    if (helpMenu) {
      auto* menu = new QMenu(&w);
      menu->addAction("Guide");
      ui.actionHelp->setMenu(menu);
    }
    w.resize(1000, 600);
  }

  QToolButton* barButton(QAction* a) const
  {
    return qobject_cast<QToolButton*>(ui.toolBar->widgetForAction(a));
  }
};

QImage drawn(const QIcon& icon, int size = 32)
{
  return icon.pixmap(QSize(size, size), 1.0).toImage().convertToFormat(
      QImage::Format_ARGB32);
}

void testMica()
{
  const bool windows11 =
      QOperatingSystemVersion::current() >=
      QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 22621);
  CHECK(MainWindow::usesFluentMica() == windows11);
}

void testLayout()
{
  Window t;
  t.w.setupFluentLayout();

  CHECK(FluentMotion::level() == FluentMotion::Level::Off);
  CHECK(t.w.testAttribute(Qt::WA_TranslucentBackground) == MainWindow::usesFluentMica());
  // one edge for everything: the sides move to the window
  CHECK(t.w.contentsMargins() == QMargins(11, 0, 12, 0));
  CHECK(t.central->layout()->contentsMargins() == QMargins(0, 6, 0, 7));

  CHECK(t.ui.listOptionsBtn->isHidden() && t.ui.openFolderMenu->isHidden());
  QToolButton* more = t.w.m_moreActionsButton;
  CHECK(more != nullptr && more->objectName() == "moreActionsBtn");
  if (!more) {
    return;
  }
  // where the gear was
  CHECK(t.ui.horizontalLayout_6->indexOf(more) == 1);
  CHECK(t.ui.horizontalLayout_6->indexOf(t.ui.listOptionsBtn) == 2);
  CHECK(more->parentWidget() == t.ui.layoutWidget);
  CHECK(more->toolTip() == "Mod list actions, backups, and folders");
  CHECK(more->accessibleName() == "More actions");
  CHECK(more->popupMode() == QToolButton::InstantPopup);
  CHECK(!more->text().isEmpty() || !more->icon().isNull());
  CHECK(more->menu() != nullptr);
  CHECK(t.w.m_fluentDashboard != nullptr && t.w.m_fluentDashboard->ui == &t.ui &&
        t.w.m_fluentDashboard->parent() == &t.w);
  CHECK(t.w.m_fluentOverflowAction != nullptr);
  CHECK(t.ui.startButton->text() == "Run");
  CHECK(t.ui.startButton->property("runState").toString() == "idle");
}

// the "more" button's menu: the list's own entries, then the folders
void testMoreMenu()
{
  Window t;
  // before the button is there
  t.w.updateMoreActionsMenu();
  CHECK(t.w.listMenus == 0);

  t.w.setupFluentLayout();
  CHECK(t.w.listMenus == 1);
  QPointer<QMenu> menu = t.w.m_moreActionsButton->menu();
  for (int i = 0; i < 2; ++i) {
    emit menu->aboutToShow();
    const auto actions = menu->actions();
    CHECK(actions.size() == 3);
    CHECK(actions.value(0) && actions.value(0)->text() == "Enable all");
    CHECK(actions.value(1) && actions.value(1)->isSeparator());
    QMenu* folders = actions.value(2) ? actions.value(2)->menu() : nullptr;
    CHECK(folders != nullptr);
    if (folders) {
      CHECK(folders->title() == "Open folder");
      CHECK(!folders->icon().isNull());
      CHECK(folders->parent() == menu);
      CHECK(folders->actions().value(0)->text() == "Game folder");
    }
  }

  // a new one replaces it, as after a change of language
  t.w.updateMoreActionsMenu();
  CHECK(t.w.listMenus == 2);
  CHECK(t.w.m_moreActionsButton->menu() != nullptr &&
        t.w.m_moreActionsButton->menu() != menu);
  pump();
  CHECK(menu == nullptr);
}

void testRunStates()
{
  Window t;
  UILocker::instance().isLocked = false;
  t.w.setupFluentLayout();
  QToolButton* run = t.ui.startButton;
  const auto state = [&] {
    return run->text() + "/" + run->property("runState").toString();
  };

  // a shortcut or a plugin starts a program: the button is left alone
  CHECK(t.w.m_OrganizerCore.aboutToRun("game.exe").value());
  CHECK(state() == "Run/idle");

  t.w.setRunState(MainWindow::RunState::Mounting);
  CHECK(state() == QString::fromUtf8("Mounting\xe2\x80\xa6/busy"));
  CHECK(t.w.m_OrganizerCore.aboutToRun("game.exe").value());
  CHECK(state() == QString::fromUtf8("Starting\xe2\x80\xa6/busy"));
  // not locked yet: a later plugin could still refuse the launch
  QTest::qWait(400);
  CHECK(state() == QString::fromUtf8("Starting\xe2\x80\xa6/busy"));
  UILocker::instance().isLocked = true;
  QTest::qWait(400);
  CHECK(state() == "Running/running");
  t.w.setRunState(MainWindow::RunState::Idle);
  CHECK(state() == "Run/idle");

  // the launch ends before the lock: nothing changes the button afterwards
  UILocker::instance().isLocked = false;
  t.w.setRunState(MainWindow::RunState::Mounting);
  CHECK(t.w.m_OrganizerCore.aboutToRun("game.exe").value());
  t.w.setRunState(MainWindow::RunState::Idle);
  UILocker::instance().isLocked = true;
  QTest::qWait(400);
  CHECK(state() == "Run/idle");
  UILocker::instance().isLocked = false;
}

void testToolbarDefaults()
{
  Window t;
  t.w.applyFluentToolbarDefaults(QSize(24, 24));
  CHECK(t.w.toolbarSize == QSize(24, 24));
  CHECK(t.w.toolbarStyle == Qt::ToolButtonTextBesideIcon);
  CHECK(t.w.m_OrganizerCore.m_settings.m_geometry.applied);
  // only the first time: the user's choice stays afterwards
  t.w.toolbarStyle.reset();
  t.w.applyFluentToolbarDefaults(QSize(48, 48));
  CHECK(t.w.toolbarSets == 1 && !t.w.toolbarStyle.has_value());
}

void testCommandBar()
{
  Window t;
  // the language is applied before the bar is arranged
  t.w.applyFluentActionIcons();
  CHECK(!t.ui.actionSettings->icon().isNull());
  CHECK(t.ui.actionSettings->iconText() == " Settings");

  t.w.setupFluentLayout();
  const auto bar = t.ui.toolBar->actions();
  CHECK(!bar.contains(t.ui.actionEndorseMO) && !bar.contains(t.ui.actionUpdate) &&
        !bar.contains(t.ui.actionHelp));
  // their shortcuts keep working
  CHECK(t.w.actions().contains(t.ui.actionEndorseMO) &&
        t.w.actions().contains(t.ui.actionUpdate) &&
        t.w.actions().contains(t.ui.actionHelp));
  CHECK(bar.value(bar.size() - 2) == t.w.m_endorseBarAction);
  CHECK(bar.value(bar.size() - 1) == t.w.m_fluentOverflowAction);

  QAction* more = t.w.m_fluentOverflowAction;
  CHECK(more->text() == "More" && more->objectName() == "actionFluentMore");
  CHECK(more->toolTip() == "Links, updates and help");
  CHECK(!more->whatsThis().isEmpty());
  CHECK(more->menu() == t.ui.actionHelp->menu());
  QToolButton* moreButton = t.barButton(more);
  CHECK(moreButton != nullptr && moreButton->objectName() == "actionFluentMore" &&
        moreButton->popupMode() == QToolButton::InstantPopup);

  QAction* endorse = t.w.m_endorseBarAction;
  CHECK(endorse->text() == "Endorse" && !endorse->isVisible());
  CHECK(endorse->toolTip() == "Endorse MO2 Revamped on Nexus Mods");
  CHECK(t.barButton(endorse) &&
        t.barButton(endorse)->objectName() == "actionEndorseBar");
  CHECK(t.w.endorseChecks == 1);
  endorse->trigger();
  CHECK(t.w.endorsed == 1);

  CHECK(t.ui.actionNotifications->priority() == QAction::LowPriority);
  CHECK(more->priority() == QAction::LowPriority);
  // labels keep a space from their icons, once; icon-only ones don't
  t.w.applyFluentActionIcons();
  for (QAction* a : {t.ui.actionChange_Game, t.ui.actionInstallMod, t.ui.actionNexus,
                     t.ui.actionModPage, t.ui.actionAdd_Profile, t.ui.action_Refresh,
                     t.ui.actionModify_Executables, t.ui.actionTool, t.ui.actionSettings,
                     t.ui.actionEndorseMO, t.ui.actionUpdate, t.ui.actionHelp, endorse}) {
    CHECK(!a->icon().isNull());
    CHECK(a->iconText().startsWith(' ') && !a->iconText().startsWith("  "));
  }
  CHECK(!more->icon().isNull());
  CHECK(!more->iconText().startsWith(' '));
  CHECK(!t.ui.actionNotifications->icon().isNull());
  CHECK(drawn(t.ui.actionSettings->icon()) == drawn(FluentIcons::glyph(0xE713)));
  CHECK(drawn(t.barButton(t.ui.actionSettings)->icon()) ==
        drawn(FluentIcons::glyph(0xE713)));
  CHECK(drawn(endorse->icon()) ==
        drawn(FluentIcons::glyph(0xE8E1, FluentIcons::Tone::Accent)));

  // the menus of the bar get the turning chevron; More doesn't
  CHECK(t.barButton(t.ui.actionNexus)->property("fluentChevron").toBool());
  CHECK(!moreButton->property("fluentChevron").toBool());
}

// Ctrl+H, the Help action's shortcut, opens the More menu
void testHelpShortcut()
{
  Window t;
  UILocker::instance().isLocked = false;
  t.w.setupFluentLayout();
  t.w.show();
  pump();
  QMenu* help = t.ui.actionHelp->menu();
  int shown   = 0;
  QObject::connect(help, &QMenu::aboutToShow, help, [&] {
    ++shown;
    QTimer::singleShot(50, help, &QMenu::close);
  });
  t.ui.actionHelp->trigger();
  pump();
  CHECK(shown == 1);

  // not while a program runs
  UILocker::instance().isLocked = true;
  t.ui.actionHelp->trigger();
  pump();
  CHECK(shown == 1);
  UILocker::instance().isLocked = false;

  t.barButton(t.w.m_fluentOverflowAction)->setEnabled(false);
  t.ui.actionHelp->trigger();
  pump();
  CHECK(shown == 1);

  // without a help menu there is none to give More
  Window bare(false);
  bare.w.setupFluentLayout();
  CHECK(bare.w.m_fluentOverflowAction->menu() == nullptr);
}

void testInstanceMenu()
{
  Window t;
  t.w.setupFluentLayout();
  QMenu* menu = t.ui.actionChange_Game->menu();
  CHECK(menu != nullptr && menu->objectName() == "instanceSwitchMenu");
  CHECK(t.barButton(t.ui.actionChange_Game)->popupMode() == QToolButton::InstantPopup);
  if (!menu) {
    return;
  }

  auto& manager    = InstanceManager::singleton();
  g_instances      = {};
  g_instances["a"] = {"Skyrim", "Vanilla"};
  g_instances["b"] = {"skyrim", "Legends"};
  g_instances["c"] = {"Fallout 4", "Mods & more", true};
  g_instances["d"] = {"", "Old"};
  g_instances["e"] = {"Rock & Roll", "Gone & lost", false, false};
  g_instances["p"] = {"Skyrim", "Nolvus (portable)"};
  manager.global   = {"a", "b", "c", "d", "e"};
  manager.portable = {"p"};
  GlobalSettings::values                      = {};
  GlobalSettings::values["InstanceGroups/id:a"] = "Lists";
  // a game mode's instance is named after its group's one already
  GlobalSettings::values["InstanceGroups/id:p"] = "Nolvus";
  GlobalSettings::values["InstanceGroups/id:e"] = "Lists";
  GlobalSettings::values["InstanceGroups/id:c"] = "Tools & tests";

  emit menu->aboutToShow();
  QStringList texts;
  for (QAction* a : menu->actions()) {
    texts << (a->isSeparator() ? QString("---") : a->text());
  }
  const QStringList expected{
      "Fallout 4",
      "Mods && more\tTools && tests",
      "---",
      "Rock && Roll",
      "Gone && lost\tNo game plugin",
      "---",
      "Skyrim",
      "Legends",
      "Nolvus (portable)",
      "Vanilla\tLists",
      "---",
      "Unknown game",
      "Old",
      "---",
      QString::fromUtf8("New instance\xe2\x80\xa6"),
      QString::fromUtf8("Manage instances\xe2\x80\xa6")};
  CHECK(texts == expected);
  if (texts != expected) {
    for (const auto& s : texts) {
      std::printf("  [%s]\n", s.toUtf8().constData());
    }
    return;
  }
  const auto at = [&](const char* text) -> QAction* {
    for (QAction* a : menu->actions()) {
      if (a->text().startsWith(text)) {
        return a;
      }
    }
    return nullptr;
  };
  // the games are headings, the open instance is checked
  CHECK(!at("Fallout 4")->isEnabled() && !at("Skyrim")->isEnabled());
  CHECK(!at("Gone")->isEnabled());
  CHECK(at("Mods")->isEnabled() && !at("Mods")->icon().isNull());
  CHECK(at("Vanilla")->isEnabled() && at("Vanilla")->icon().isNull());

  InstanceManagerDialog::asked.clear();
  g_exitAsked = 0;
  // the open one: nothing to do
  at("Mods")->trigger();
  CHECK(InstanceManagerDialog::asked.isEmpty() && g_exitAsked == 0);
  // the user says no
  InstanceManagerDialog::answer = false;
  at("Vanilla")->trigger();
  CHECK(InstanceManagerDialog::asked == QStringList{"Vanilla"});
  CHECK(g_exitAsked == 0 && manager.made.isEmpty());
  // MO2 can't close: the instance stays the one it was
  InstanceManagerDialog::answer = true;
  g_exitAnswer                  = false;
  at("Vanilla")->trigger();
  CHECK(g_exitAsked == 1 && manager.made.isEmpty());
  CHECK(g_exitFlags == ExitFlags(Exit::Restart));
  g_exitAnswer = true;
  at("Vanilla")->trigger();
  at("Nolvus")->trigger();
  CHECK((manager.made == QStringList{"a|global", "p|portable"}));

  Settings settings;
  Settings::current           = &settings;
  CreateInstanceDialog::shown = 0;
  at("New instance")->trigger();
  CHECK(CreateInstanceDialog::shown == 1);
  CHECK(CreateInstanceDialog::owner == &t.w && CreateInstanceDialog::with == &settings);
  Settings::current = nullptr;
  t.w.manageAsked   = 0;
  at("Manage instances")->trigger();
  CHECK(t.w.manageAsked == 1);

  // filled afresh each time it opens
  g_instances    = {};
  manager.global = {};
  manager.portable.clear();
  emit menu->aboutToShow();
  CHECK(menu->actions().size() == 3);
  CHECK(menu->actions().value(0)->isSeparator());
}

// the Run button's icon is drawn in the color of its text
void testRunIcon()
{
  Window t;
  QPalette palette = t.ui.startButton->palette();
  palette.setColor(QPalette::ButtonText, QColor(200, 10, 10));
  t.ui.startButton->setPalette(palette);
  t.w.setupFluentLayout();
  const int gap = FluentIcons::gapWidth();

  // every solid pixel of the glyph has the color (give or take the rounding)
  const auto iconIs = [&](const QColor& color) {
    const QImage image = drawn(t.ui.startButton->icon(), 20 + gap);
    int solid          = 0;
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        const QColor c = image.pixelColor(x, y);
        if (c.alpha() < 128) {
          continue;
        }
        if (qAbs(c.red() - color.red()) > 6 || qAbs(c.green() - color.green()) > 6 ||
            qAbs(c.blue() - color.blue()) > 6) {
          return false;
        }
        ++solid;
      }
    }
    return solid > 10;
  };
  CHECK(t.ui.startButton->iconSize() == QSize(20 + gap, 20));
  CHECK(iconIs(QColor(200, 10, 10)));

  palette.setColor(QPalette::ButtonText, QColor(10, 200, 10));
  t.ui.startButton->setPalette(palette);
  pump();
  CHECK(iconIs(QColor(10, 200, 10)));
  // the gap isn't added again
  CHECK(t.ui.startButton->iconSize() == QSize(20 + gap, 20));

  // a theme that sizes the icon otherwise: its size, with the gap
  t.ui.startButton->setIconSize(QSize(24, 24));
  palette.setColor(QPalette::ButtonText, QColor(10, 10, 200));
  t.ui.startButton->setPalette(palette);
  pump();
  CHECK(t.ui.startButton->iconSize() == QSize(24 + gap, 24));
  // the same color again changes nothing
  const qint64 key = t.ui.startButton->icon().cacheKey();
  QEvent restyled(QEvent::StyleChange);
  QApplication::sendEvent(t.ui.startButton, &restyled);
  CHECK(t.ui.startButton->icon().cacheKey() == key);
}

void testToolIcons()
{
  const struct
  {
    const char* name;
    char16_t glyph;
  } cases[] = {{"Startup manager", 0xE768}, {"Transfer SAVES", 0xE74E},
               {"DLL checker", 0xE943},     {"Native plugins", 0xE943},
               {"INI editor", 0xE70F},      {"Something else", 0xE90F}};
  for (const auto& c : cases) {
    CHECK(drawn(MainWindow::fluentToolIcon(c.name)) == drawn(FluentIcons::glyph(c.glyph)));
  }
  CHECK(drawn(FluentIcons::glyph(0xE768)) != drawn(FluentIcons::glyph(0xE90F)));
}

void testNotificationIcon()
{
  Window t;
  const QSize size(32, 32);
  const QImage quiet = drawn(t.w.fluentNotificationIcon(0));
  const QImage three = drawn(t.w.fluentNotificationIcon(3));
  CHECK(quiet.size() == size && three.size() == size);
  CHECK(quiet != three);
  CHECK(three != drawn(t.w.fluentNotificationIcon(1)));
  CHECK(three != drawn(t.w.fluentNotificationIcon(20)));
  CHECK(drawn(t.w.fluentNotificationIcon(99)) != drawn(t.w.fluentNotificationIcon(100)));
  CHECK(drawn(t.w.fluentNotificationIcon(100)) == drawn(t.w.fluentNotificationIcon(501)));
  // a bar wider than high: the bell stays square, in the middle
  t.ui.toolBar->setIconSize(QSize(48, 24));
  const QPixmap wide = t.w.fluentNotificationIcon(1).pixmap(QSize(48, 24), 1.0);
  CHECK(wide.size() == QSize(48, 24));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  // the offscreen platform has no fonts of its own: without Windows' icon fonts the
  // glyphs draw nothing, in any color and all alike
  const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
  for (const char* file : {"SegoeIcons.ttf", "segmdl2.ttf"}) {
    QFontDatabase::addApplicationFont(fonts + file);
  }

  testMica();
  testLayout();
  testMoreMenu();
  testRunStates();
  testToolbarDefaults();
  testCommandBar();
  testHelpShortcut();
  testInstanceMenu();
  testRunIcon();
  testToolIcons();
  testNotificationIcon();

  return kit::finish("fluentmainwindow_test");
}

// MO2 Revamped: tests for the Settings window (settingsdialog.cpp) and its pages (not shipped):
// what is shown for the managed game, the pages built on demand, Help, Cancel keeping
// everything as it was, OK saving what each page shows, the questions OK asks before the mods
// folder moves or a base folder is made, the Appearance page's themes, display and toolbar
// choices, the Nexus page (the account, the preferred servers, clearing the cache, the
// download links' handler, connecting with an API key and signing in) and the Plugins page
// (what is listed, the plugins' options, turning plugins on and off).
// The real Settings on ini files in the temp folder and the real window layout; the plugins,
// Nexus, the categories window, the theme editor, the guide, the Recycle Bin, the browser and
// Explorer are stand-ins (settingsdialog_fakes.h and below), and the Windows credentials are
// kept in memory (the user's own are never read or written). The only program started is the
// tests' harmless tool.exe, as the download links' helper. Offscreen (its own clipboard).
// Build and run: coverage.ps1 -Only organizer -OnlyTests settingsdialog_test
#include "settingsdialog.h"
#include "settingsdialogdeveloper.h"

#include "circularuihelpers.h"
#include "colortable.h"
#include "disableproxyplugindialog.h"
#include "eldenringsavesettings.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "fluentsettings.h"
#include "fluentswitch.h"
#include "game_features.h"
#include "log.h"
#include "noeditdelegate.h"
#include "quickui.h"
#include "revampedguide.h"
#include "revampedtheme.h"
#include "reachprivate.h"
#include "revampedversion.h"
#include "selfupdater.h"
#include "serverinfo.h"
#include "settings.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "spawn.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_nexusmanualkey.h"
#include "ui_settingsdialog.h"
#include "usertheme.h"

#include <dataarchives.h>
#include <gameplugins.h>
#include <moddatacontent.h>
#include <bsainvalidation.h>
#include <unmanagedmods.h>
#include <report.h>
#include <tutorialmanager.h>
#include <utility.h>
#include <questionboxmemory.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTest>
#include <QTimer>
#include <QToolBar>

#include <Windows.h>
#include <wincred.h>

#include <deque>
#include <map>

using namespace MOBase;

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

// ---- the Windows credentials, in memory

namespace
{
std::map<std::wstring, std::wstring> g_credentials;
bool g_credentialFails = false;
}  // namespace

BOOL testCredWrite(PCREDENTIALW cred, DWORD)
{
  if (g_credentialFails) {
    ::SetLastError(ERROR_NO_SUCH_LOGON_SESSION);
    return FALSE;
  }
  g_credentials[cred->TargetName] =
      std::wstring(reinterpret_cast<const wchar_t*>(cred->CredentialBlob),
                   cred->CredentialBlobSize / sizeof(wchar_t));
  return TRUE;
}

BOOL testCredDelete(LPCWSTR name, DWORD, DWORD)
{
  if (g_credentialFails) {
    ::SetLastError(ERROR_NO_SUCH_LOGON_SESSION);
    return FALSE;
  }
  if (g_credentials.erase(name) == 0) {
    ::SetLastError(ERROR_NOT_FOUND);
    return FALSE;
  }
  return TRUE;
}

BOOL testCredRead(LPCWSTR name, DWORD, DWORD, PCREDENTIALW* out)
{
  const auto found = g_credentials.find(name);
  if (found == g_credentials.end()) {
    ::SetLastError(ERROR_NOT_FOUND);
    return FALSE;
  }
  static CREDENTIALW cred;
  static std::wstring blob;
  blob                    = found->second;
  cred                    = {};
  cred.CredentialBlob     = reinterpret_cast<LPBYTE>(blob.data());
  cred.CredentialBlobSize = static_cast<DWORD>(blob.size() * sizeof(wchar_t));
  *out                    = &cred;
  return TRUE;
}

void testCredFree(PVOID) {}

#undef CredWrite
#undef CredRead
#undef CredDelete
#define CredWriteW testCredWrite
#define CredReadW testCredRead
#define CredDeleteW testCredDelete
#define CredFree testCredFree
#include "settingsutilities.cpp"
#undef CredFree
#undef CredDeleteW
#undef CredReadW
#undef CredWriteW

// ---- the browser, Explorer, the Recycle Bin

namespace
{
QStringList g_browsed;
QStringList g_explored;
QStringList g_removed;  // what was moved to the Recycle Bin
bool g_removeFails = false;
}  // namespace

namespace testshell
{
void Open(const QUrl& url)
{
  g_browsed << url.toString();
}
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

namespace MOShared
{
ShellRemoveResult testShellRemove(const QStringList& paths, bool recycle, QWidget*)
{
  g_removed << paths;
  ShellRemoveResult r;
  if (!recycle) {
    g_removed << "NOT RECYCLED";
  }
  if (g_removeFails) {
    r.remaining = paths;
  }
  return r;
}
}  // namespace MOShared

// ---- the theme editor

#define MO2R_THEMEEDITORDIALOG_H

class ThemeEditorDialog
{
public:
  static inline int opened       = 0;
  static inline QString saves;    // the file the next editor saves, empty: cancelled
  static inline QString edited;   // the theme the last editor was opened on
  static inline QString inUse;

  ThemeEditorDialog(QWidget*, const QString& dir, const QString& styleInUse,
                    const UserTheme::Theme* existing,
                    std::function<void(const QString&)> apply)
      : m_dir(dir), m_apply(std::move(apply))
  {
    ++opened;
    edited = existing != nullptr ? existing->fileName : QString();
    inUse  = styleInUse;
  }
  int exec()
  {
    if (saves.isEmpty()) {
      return QDialog::Rejected;
    }
    kit::write(m_dir + "/" + saves, "/* mo2r-theme\n name: Mine\n base: light\n*/\n");
    m_apply(saves);
    return QDialog::Accepted;
  }
  QString savedFileName() const { return saves; }

private:
  QString m_dir;
  std::function<void(const QString&)> m_apply;
};

#define shell testshell
#define shellRemove testShellRemove
#include "settingsdialognexus.cpp"
#include "settingsdialogtheme.cpp"
#undef shellRemove
#undef shell

// the Nexus page's "Connect to Nexus" button, which this build leaves out
struct ConnectButton
{
  using type = QAbstractButton* NexusConnectionUI::*;
  friend type reach(ConnectButton);
};
template struct Reach<ConnectButton, &NexusConnectionUI::m_connect>;

// ---- the guide, the Qt Quick setting, back-dating

namespace
{
QStringList g_guide;
bool g_quick = false;
}  // namespace

namespace RevampedGuide
{
void show(QWidget*, const QString& topic, const Action&, const QString&)
{
  g_guide << topic;
}
}  // namespace RevampedGuide

namespace QuickUi
{
bool stored()
{
  return g_quick;
}
void setStored(bool on)
{
  g_quick = on;
}
}  // namespace QuickUi

namespace helper
{
bool backdateBSAs(QWidget*, const std::wstring&, const std::wstring&)
{
  return true;
}
}  // namespace helper

namespace
{
QString g_root;
QString g_app;  // the folder beside the test's exe

QString native(const QString& p)
{
  return QDir::toNativeSeparators(p);
}

void pump(int ms = 30)
{
  QTest::qWait(ms);
}

// answers the message boxes with the next button queued (else the default one) and keeps
// their texts; other windows are left to the test
class Boxes : public QObject
{
public:
  std::deque<QMessageBox::StandardButton> answers;
  // for boxes with buttons of their own: the text of the button to press
  std::deque<QString> pressText;
  QStringList texts;

  Boxes()
  {
    auto* timer = new QTimer(this);
    QObject::connect(timer, &QTimer::timeout, this, [this] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      if (box == nullptr) {
        return;
      }
      texts << box->text();
      QAbstractButton* target = nullptr;
      if (!pressText.empty()) {
        for (auto* b : box->buttons()) {
          if (b->text() == pressText.front()) {
            target = b;
          }
        }
        pressText.pop_front();
      }
      if (target == nullptr && !answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (target == nullptr) {
        target = box->defaultButton();
      }
      if (target == nullptr && !box->buttons().isEmpty()) {
        target = box->buttons().first();
      }
      target->click();
    });
    timer->start(10);
  }

  bool said(const QString& part) const
  {
    return !texts.filter(part).isEmpty();
  }
};
Boxes* g_boxes = nullptr;

// runs `body` on the next modal window with this object name
void onModal(const QString& name, std::function<void(QDialog*)> body)
{
  auto* timer = new QTimer(qApp);
  auto* left  = new int(800);
  QObject::connect(timer, &QTimer::timeout, qApp, [timer, name, body, left] {
    auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (d != nullptr && d->objectName() == name) {
      timer->stop();
      timer->deleteLater();
      delete left;
      body(d);
    } else if (--*left <= 0) {
      timer->stop();
      timer->deleteLater();
      delete left;
      kit::check(false, "the expected window never opened", __LINE__);
    }
  });
  timer->start(10);
}

class Game : public uitest::FakeGame
{
public:
  QString m_path;
  QString m_binary = "game.exe";
  QString m_short  = "skyrimse";
  QString m_id     = "Fake Skyrim";
  QStringList m_inis{"skyrim.ini"};
  SortMechanism m_sort = SortMechanism::LOOT;
  Game() : FakeGame("Fake Skyrim") {}
  QString name() const override { return m_id; }
  QString localizedName() const override { return m_id; }
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return "skyrimspecialedition"; }
  QStringList validShortNames() const override { return {"skyrim"}; }
  QString steamAPPId() const override { return "489830"; }
  QDir gameDirectory() const override { return QDir(m_path); }
  QDir dataDirectory() const override { return QDir(m_path + "/Data"); }
  QString binaryName() const override { return m_binary; }
  QStringList iniFiles() const override { return m_inis; }
  SortMechanism sortMechanism() const override { return m_sort; }
};

class Plugin : public IPlugin
{
public:
  QString m_name;
  QList<PluginSetting> m_settings;
  explicit Plugin(QString name, QList<PluginSetting> settings = {})
      : m_name(std::move(name)), m_settings(std::move(settings))
  {}
  bool init(IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return "Author of " + m_name; }
  QString description() const override { return "What " + m_name + " does"; }
  VersionInfo version() const override { return VersionInfo(1, 2, 3); }
  QList<PluginSetting> settings() const override { return m_settings; }
};

// an instance in the temp folder with its settings and a Settings window over a main window
struct Rig
{
  QString dir;
  Game game;
  PluginContainer plugins;
  NexusInterface nexus;
  std::unique_ptr<Settings> settings;
  std::unique_ptr<QMainWindow> window;
  std::unique_ptr<SettingsDialog> d;

  explicit Rig(const QString& extra = {})
  {
    static int count = 0;
    dir              = g_root + "/instance" + QString::number(++count);
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    kit::write(dir + "/ModOrganizer.ini", ("[Settings]\n" + extra + "\n").toUtf8());
    kit::write(g_root + "/game/game.exe", "MZ");
    game.m_path = g_root + "/game";
    qApp->setProperty("dataPath", dir);
    qApp->setProperty("managed_game",
                      QVariant::fromValue(static_cast<IPluginGame*>(&game)));
    qApp->setProperty("revampedSettingsStartPage", QVariant());
    settings = std::make_unique<Settings>(dir + "/ModOrganizer.ini", true);
    settings->game().setPlugin(&game);
    NexusInterface::current = &nexus;
    plugins.managed         = &game;
    g_credentials.clear();
    g_credentialFails = false;
    g_browsed.clear();
    g_explored.clear();
    g_removed.clear();
    g_removeFails = false;
    g_guide.clear();
    g_quick = false;
    g_boxes->texts.clear();
    g_boxes->answers.clear();
    g_boxes->pressText.clear();
    MessageDialog::shown.clear();
    CategoriesDialog::opened = CategoriesDialog::committed = 0;
    CategoriesDialog::accept                               = false;
    ColorTable::loaded = ColorTable::reset = ColorTable::committed = 0;
    ThemeEditorDialog::opened                                      = 0;
    ThemeEditorDialog::saves.clear();
    GlobalSettings::setDeveloperMode(false);
    GlobalSettings::setInterfaceScale(100);
    GlobalSettings::setGreyscaleText(false);
    GlobalSettings::setNoticeSoundOnly(false);
  }

  ~Rig()
  {
    d.reset();
    window.reset();
    settings.reset();
    NexusInterface::current = nullptr;
  }

  // a Bethesda game's features
  void bethesda()
  {
    auto& f = plugins.features.have;
    f     = {std::type_index(typeid(GamePlugins)), std::type_index(typeid(DataArchives)),
             std::type_index(typeid(BSAInvalidation)),
             std::type_index(typeid(UnmanagedMods)),
             std::type_index(typeid(ModDataContent))};
  }

  // MO2's main window, as the Appearance page asks it
  QMainWindow* mainWindow()
  {
    window  = std::make_unique<QMainWindow>();
    auto* t = window->addToolBar("main");
    t->setObjectName("toolBar");
    t->setIconSize(QSize(20, 20));
    t->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    window->statusBar()->setObjectName("statusBar");
    auto* dock = new QDockWidget("Log", window.get());
    dock->setObjectName("logDock");
    window->addDockWidget(Qt::BottomDockWidgetArea, dock);
    window->show();
    return window.get();
  }

  SettingsDialog& make()
  {
    d = std::make_unique<SettingsDialog>(&plugins, *settings, window.get());
    return *d;
  }

  // opens the window as MO2 does; `body` runs inside it and must close it
  int exec(std::function<void()> body)
  {
    if (!d) {
      make();
    }
    QTimer::singleShot(0, d.get(), [this, body] {
      body();
    });
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, d.get(), [this] {
      kit::check(false, "the Settings window stayed open", __LINE__);
      d->reject();
    });
    watchdog.start(20000);
    return d->exec();
  }

  template <class T>
  T* w(const char* name)
  {
    T* found = d->findChild<T*>(name);
    if (found == nullptr) {
      std::printf("no widget %s\n", name);
      std::fflush(stdout);
      std::exit(3);
    }
    return found;
  }
  QCheckBox* box(const char* name) { return w<QCheckBox>(name); }
  QComboBox* combo(const char* name) { return w<QComboBox>(name); }
  QLineEdit* edit(const char* name) { return w<QLineEdit>(name); }
  QPushButton* button(const char* name) { return w<QPushButton>(name); }
  QPushButton* buttonText(const QString& text)
  {
    for (auto* b : d->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    kit::check(false, "no button with that text", __LINE__);
    std::exit(3);
  }
  QTabWidget* tabs() { return w<QTabWidget>("tabWidget"); }
  void page(const char* name)
  {
    tabs()->setCurrentWidget(w<QWidget>(name));
    pump(20);
  }
  void ok()
  {
    d->findChild<QDialogButtonBox*>("buttonBox")->button(QDialogButtonBox::Ok)->click();
  }
  void cancel()
  {
    d->findChild<QDialogButtonBox*>("buttonBox")
        ->button(QDialogButtonBox::Cancel)
        ->click();
  }

  // what the ini holds for a key, once written
  QVariant stored(const QString& key)
  {
    settings->sync();
    QSettings s(dir + "/ModOrganizer.ini", QSettings::IniFormat);
    return s.value(key);
  }
  bool has(const QString& key) { return stored(key).isValid(); }
};

// ---- the window

void instanceOptions()
{
  Rig r;
  r.bethesda();
  const QStringList keys{"ignoreOlderNexus", "replaceWithoutAsking", "recycleWithoutAsking"};
  for (int step = 0; step < 3; ++step) {
    r.make();
    r.exec([&] {
      for (const auto& k : keys) {
        auto* box = r.box(k.toUtf8().constData());
        CHECK(box->isChecked() == (step == 2));
        box->setChecked(true);
      }
      if (step == 1) r.ok();
      else r.cancel();
    });
    r.d.reset();
  }
}

void windowAndPages()
{
  Rig r;
  r.bethesda();
  r.make();
  CHECK(r.tabs()->count() == 8);
  CHECK(r.d->findChild<QWidget*>("developerTab") == nullptr);
  CHECK(r.d->pluginContainer() == &r.plugins);
  CHECK(r.d->parentWidgetForDialogs() == nullptr);  // not shown yet
  CHECK(r.d->exitNeeded() == Exit::None && !r.d->restartConfirmed());
  // Help opens the guide at the page shown
  r.button("settingsHelpButton")->click();
  CHECK((g_guide == QStringList{"settings:generalTab"}));
  // the pages that move their layout are prepared once the window is up
  CHECK(r.d->findChild<QComboBox*>("interfaceScaleBox") == nullptr);
  pump(400);
  CHECK(r.d->findChild<QComboBox*>("interfaceScaleBox") != nullptr);
  CHECK(r.d->findChild<QGroupBox*>("pathsStorageGroup") != nullptr);
  CHECK(r.d->findChild<QLabel*>("pluginDetailsName") == nullptr);  // on its first visit
  r.page("pluginsTab");
  CHECK(r.d->findChild<QLabel*>("pluginDetailsName") != nullptr);
  r.page("workaroundTab");
  r.button("settingsHelpButton")->click();
  CHECK(g_guide.last() == "settings:workaroundTab");
}

// the options that mean nothing for a game aren't shown
void optionsForTheGame()
{
  {
    Rig r;
    r.bethesda();
    r.make();
    for (const char* name : {"localINIs", "localSaves", "automaticArchiveInvalidation",
                             "forceEnableBox", "enableArchiveParsingBox",
                             "displayForeignBox", "collapsibleSeparatorsIconsContentsBox"}) {
      CHECK(!r.box(name)->isHidden());
    }
    CHECK(!r.button("bsaDateBtn")->isHidden());
    CHECK(!r.w<QGroupBox>("diagnosticsLootGroup")->isHidden());
  }
  {
    // a game without plugins, archives or INI files, like Elden Ring
    Rig r;
    r.game.m_short = "eldenring";
    r.game.m_inis.clear();
    r.game.m_sort = IPluginGame::SortMechanism::NONE;
    r.make();
    for (const char* name : {"localINIs", "localSaves", "automaticArchiveInvalidation",
                             "forceEnableBox", "enableArchiveParsingBox",
                             "displayForeignBox", "collapsibleSeparatorsIconsContentsBox"}) {
      CHECK(r.box(name)->isHidden());
    }
    CHECK(r.w<QGroupBox>("groupBox_8")->isHidden());
    CHECK(r.button("bsaDateBtn")->isHidden());
    CHECK(r.w<QGroupBox>("diagnosticsLootGroup")->isHidden());
    CHECK(r.w<QGroupBox>("workaroundsOptionsBox")->title() == "MO2 behavior");
    CHECK(r.w<QLabel>("collapsibleSeparatorsHighlightLabel")->text() == "Highlights");
  }
  {
    // no plugin container (nothing known about the game): everything stays
    Rig r;
    r.game.m_inis.clear();
    r.d = std::make_unique<SettingsDialog>(nullptr, *r.settings, nullptr);
    CHECK(!r.box("localINIs")->isHidden() && !r.box("forceEnableBox")->isHidden());
  }
}

// where it opens: the page last shown, or the one the guide asked for
void startingPage()
{
  Rig r;
  r.exec([&] {
    r.page("diagnosticsTab");
    CHECK(r.d->parentWidgetForDialogs() == r.d.get());
    r.cancel();
  });
  r.d.reset();
  r.exec([&] {
    CHECK(r.tabs()->currentWidget()->objectName() == "diagnosticsTab");
    r.cancel();
  });
  r.d.reset();
  qApp->setProperty("revampedSettingsStartPage", "nexusTab");
  r.exec([&] {
    CHECK(r.tabs()->currentWidget()->objectName() == "nexusTab");
    r.cancel();
  });
  CHECK(!qApp->property("revampedSettingsStartPage").isValid() ||
        qApp->property("revampedSettingsStartPage").toString().isEmpty());
}

// ---- OK and Cancel

void generalPage()
{
  Rig r;
  r.bethesda();
  r.settings->interface().setLanguage("en_US");
  QSignalSpy language(r.settings.get(), &Settings::languageChanged);
  const auto change = [&] {
    auto* box = r.combo("languageBox");
    CHECK(box->findData("de") >= 0 && box->findData("zh_CN") >= 0 &&
          box->findData("zh_TW") >= 0 && box->findData("es") >= 0);
    CHECK(box->itemText(box->findData("zh_TW")) == QStringLiteral("\u7E41\u9AD4\u4E2D\u6587"));
    // only Revamped's file, and both files: each language once
    CHECK(box->findData("cs") >= 0);
    int german = 0;
    for (int i = 0; i < box->count(); ++i) {
      german += box->itemData(i).toString() == "de" ? 1 : 0;
    }
    CHECK(german == 1);
    CHECK(box->itemText(box->findData("zh_CN")) == QStringLiteral("\u7B80\u4F53\u4E2D\u6587"));
    CHECK(box->currentData().toString() == "en_US");
    box->setCurrentIndex(box->findData("de"));
    for (const char* name : {"compactBox", "showMetaBox", "hideDownloadInstallBox",
                             "localINIs", "localSaves", "automaticArchiveInvalidation",
                             "centerDialogs", "changeGameConfirmation",
                             "doubleClickPreviews", "noticeSoundOnlyBox"}) {
      r.box(name)->toggle();
    }
    // the channel only matters while updates are looked for
    auto* check = r.box("checkForUpdates");
    check->setChecked(false);
    CHECK(!r.combo("updateChannelBox")->isEnabled());
    check->setChecked(true);
    CHECK(r.combo("updateChannelBox")->isEnabled());
    r.combo("updateChannelBox")->setCurrentIndex(2);
    check->setChecked(false);
  };
  const bool compact = r.settings->interface().compactDownloads();
  const bool inis    = r.settings->profileLocalInis();
  const bool centred = r.settings->geometry().centerDialogs();

  // Cancel: nothing kept
  CHECK(r.exec([&] {
          change();
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(r.settings->interface().language() == "en_US" && language.isEmpty());
  CHECK(r.settings->interface().compactDownloads() == compact);
  CHECK(r.settings->checkForUpdates());
  CHECK(!r.has("Settings/update_channel"));
  CHECK(!GlobalSettings::noticeSoundOnly());

  // OK: all of it
  r.d.reset();
  CHECK(r.exec([&] {
          change();
          r.ok();
        }) == QDialog::Accepted);
  CHECK(r.settings->interface().language() == "de" && language.size() == 1);
  CHECK(GlobalSettings::language() == "de");
  CHECK(r.settings->interface().compactDownloads() != compact);
  CHECK(r.settings->profileLocalInis() != inis);
  CHECK(r.settings->geometry().centerDialogs() != centred);
  CHECK(!r.settings->checkForUpdates());
  CHECK(r.settings->updateChannel() == static_cast<UpdateChannel>(2));
  CHECK(GlobalSettings::noticeSoundOnly());

  // an untouched language that shows as its short code isn't a change
  r.d.reset();
  r.settings->interface().setLanguage("de_DE");
  language.clear();
  r.exec([&] {
    CHECK(r.combo("languageBox")->currentData().toString() == "de");
    r.ok();
  });
  CHECK(r.settings->interface().language() == "de_DE" && language.isEmpty());
}

// a stored language without a translation here shows English; OK without choosing keeps it
void languageWithoutTranslation()
{
  Rig r;
  r.settings->interface().setLanguage("xx");
  QSignalSpy language(r.settings.get(), &Settings::languageChanged);
  r.exec([&] {
    CHECK(r.combo("languageBox")->currentData().toString() == "en_US");
    r.ok();
  });
  CHECK(r.settings->interface().language() == "xx" && language.isEmpty());
  // A deliberate click on the visible fallback still counts as a choice.
  r.d.reset();
  r.exec([&] {
    auto* box = r.combo("languageBox");
    emit box->activated(box->currentIndex());
    r.cancel();
  });
  CHECK(r.settings->interface().language() == "xx" && language.isEmpty());
  r.d.reset();
  r.exec([&] {
    auto* box = r.combo("languageBox");
    emit box->activated(box->currentIndex());
    r.ok();
  });
  CHECK(r.settings->interface().language() == "en_US" && language.size() == 1);
  CHECK(GlobalSettings::language() == "en_US");
  language.clear();
  r.settings->interface().setLanguage("xx");
  // a language chosen there replaces it
  r.d.reset();
  r.exec([&] {
    auto* box = r.combo("languageBox");
    box->setCurrentIndex(box->findData("es"));
    r.ok();
  });
  CHECK(r.settings->interface().language() == "es" && language.size() == 1);
}

void resetDialogChoices()
{
  Rig r;
  QuestionBoxMemory::setWindowMemory("someQuestion", QDialogButtonBox::Yes);
  r.settings->sync();
  const auto kept = [&] {
    r.settings->sync();
    QSettings s(r.dir + "/ModOrganizer.ini", QSettings::IniFormat);
    s.beginGroup("DialogChoices");
    return !s.allKeys().isEmpty();
  };
  CHECK(kept());
  GlobalSettings::setHideCreateInstanceIntro(true);
  r.make();
  g_boxes->answers = {QMessageBox::No};
  r.button("resetDialogsButton")->click();
  CHECK(kept() && GlobalSettings::hideCreateInstanceIntro());
  g_boxes->answers = {QMessageBox::Yes};
  r.button("resetDialogsButton")->click();
  CHECK(!kept() && !GlobalSettings::hideCreateInstanceIntro());
}

void modListPage()
{
  Rig r;
  r.bethesda();
  const char* boxes[] = {"colorSeparatorsBox",
                         "displayForeignBox",
                         "collapsibleSeparatorsHighlightFromBox",
                         "collapsibleSeparatorsHighlightToBox",
                         "collapsibleSeparatorsPerProfileBox",
                         "saveFiltersBox",
                         "autoCollapseDelayBox",
                         "checkUpdateInstallBox",
                         "collapsibleSeparatorsIconsConflictsBox",
                         "collapsibleSeparatorsIconsFlagsBox",
                         "collapsibleSeparatorsIconsContentsBox",
                         "collapsibleSeparatorsIconsVersionBox"};
  std::map<QString, bool> before;
  r.exec([&] {
    r.page("uiTab");
    for (const char* name : boxes) {
      before[name] = r.box(name)->isChecked();
      r.box(name)->toggle();
    }
    r.combo("newSeparatorColorBox")->setCurrentIndex(1);
    // with the separators collapsible in neither order, their options are off
    auto* asc = r.box("collapsibleSeparatorsAscBox");
    auto* dsc = r.box("collapsibleSeparatorsDscBox");
    asc->setChecked(false);
    dsc->setChecked(false);
    CHECK(!r.box("collapsibleSeparatorsPerProfileBox")->isEnabled());
    CHECK(asc->isEnabled() && dsc->isEnabled());
    dsc->setChecked(true);
    CHECK(r.box("collapsibleSeparatorsPerProfileBox")->isEnabled());
    // the categories are saved only when their window is accepted
    r.button("categoriesBtn")->click();
    CHECK(CategoriesDialog::opened == 1 && CategoriesDialog::committed == 0);
    CategoriesDialog::accept = true;
    r.button("categoriesBtn")->click();
    CHECK(CategoriesDialog::committed == 1);
    r.ok();
  });
  CHECK(!r.settings->interface().collapsibleSeparators(Qt::AscendingOrder));
  CHECK(r.settings->interface().collapsibleSeparators(Qt::DescendingOrder));
  CHECK(static_cast<int>(r.settings->colors().newSeparatorColor()) == 1);
  r.d.reset();
  r.exec([&] {
    r.page("uiTab");
    for (const char* name : boxes) {
      CHECK(r.box(name)->isChecked() != before[name]);
    }
    r.cancel();
  });
}

void diagnosticsAndDeveloper()
{
  GlobalSettings::setDeveloperMode(true);
  Rig r;
  GlobalSettings::setDeveloperMode(true);
  r.exec([&] {
    CHECK(r.tabs()->count() == 9);
    r.page("diagnosticsTab");
    auto* log = r.combo("logLevelBox");
    log->setCurrentIndex(log->findData(log::Warning));
    auto* loot = r.combo("lootLogLevel");
    loot->setCurrentIndex(loot->findData(static_cast<int>(lootcli::LogLevels::Error)));
    auto* dumps = r.combo("dumpsTypeBox");
    dumps->setCurrentIndex(
        dumps->findData(static_cast<int>(env::CoreDumpTypes::Full)));
    r.w<QSpinBox>("dumpsMaxEdit")->setValue(7);
    const QString text = r.w<QLabel>("diagnosticsExplainedLabel")->text();
    CHECK(text.contains("crashDumps") && !text.contains("LOGS_") &&
          !text.contains("DUMPS_"));
    r.page("developerTab");
    r.box("developerModeBox")->setChecked(false);
    r.ok();
  });
  CHECK(r.settings->diagnostics().logLevel() == log::Warning);
  CHECK(r.settings->diagnostics().lootLogLevel() == lootcli::LogLevels::Error);
  CHECK(r.settings->diagnostics().coreDumpType() == env::CoreDumpTypes::Full);
  CHECK(r.settings->diagnostics().maxCoreDumps() == 7);
  CHECK(!GlobalSettings::developerMode());
  CHECK(qApp->property("revampedDeveloperMode").toBool() == false);
  // gone the next time, and the choices shown again
  r.d.reset();
  r.exec([&] {
    CHECK(r.tabs()->count() == 8);
    r.page("diagnosticsTab");
    CHECK(r.combo("logLevelBox")->currentData().toInt() == log::Warning);
    CHECK(r.combo("dumpsTypeBox")->currentData().toInt() ==
          static_cast<int>(env::CoreDumpTypes::Full));
    CHECK(r.w<QSpinBox>("dumpsMaxEdit")->value() == 7);
    r.cancel();
  });
  // The dialog also initializes this page in the background. Opening and
  // accepting it must not lower a saved limit and trigger dump removal.
  r.d.reset();
  r.settings->diagnostics().setMaxCoreDumps(150);
  r.exec([&] {
    r.page("diagnosticsTab");
    CHECK(r.w<QSpinBox>("dumpsMaxEdit")->value() == 150);
    r.ok();
  });
  CHECK(r.settings->diagnostics().maxCoreDumps() == 150);
}

// ---- Paths: what OK asks before saving

void modsFolderQuestion()
{
  Rig r;
  const QString mods = r.dir + "/mods";
  // OK with the page opened and nothing changed asks nothing
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.ok();
        }) == QDialog::Accepted);
  CHECK(g_boxes->texts.isEmpty());
  // the same folder written another way is the same folder
  r.d.reset();
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->setText(native(mods).toUpper() + "\\");
          r.ok();
        }) == QDialog::Accepted);
  CHECK(g_boxes->texts.isEmpty());
  r.settings->paths().setMods("");

  // another folder: No keeps the window open and nothing is saved
  const QString other = r.dir + "/othermods";
  r.d.reset();
  g_boxes->answers = {QMessageBox::No};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->setText(native(other));
          r.ok();
          CHECK(r.d->isVisible());
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(g_boxes->said("Every profile uses the mods folder"));
  CHECK(!r.has("Settings/mod_directory") && !QDir(other).exists());
  // the default answer is No too
  r.d.reset();
  r.exec([&] {
    r.page("pathsTab");
    r.edit("modDirEdit")->setText(native(other));
    r.ok();
    CHECK(r.d->isVisible());
    r.cancel();
  });
  CHECK(!r.has("Settings/mod_directory"));
  // Yes saves it
  r.d.reset();
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->setText(native(other));
          r.ok();
        }) == QDialog::Accepted);
  CHECK(QDir::cleanPath(r.stored("Settings/mod_directory").toString()) == other);
  CHECK(QDir(other).exists());
  // back to the default by emptying the field: asked as well
  r.d.reset();
  g_boxes->texts.clear();
  g_boxes->answers = {QMessageBox::Yes};
  r.exec([&] {
    r.page("pathsTab");
    r.edit("modDirEdit")->clear();
    r.ok();
  });
  CHECK(g_boxes->said("Every profile uses the mods folder"));
  CHECK(!r.has("Settings/mod_directory"));
}

// a change elsewhere never asks about the mods folder when the Paths page wasn't opened
void otherPagesAskNothing()
{
  Rig r("mod_directory=Q:/offline/mods");
  r.make();
  // only Paths is prepared later on its own: OK before it is
  CHECK(r.exec([&] {
          r.box("compactBox")->toggle();
          r.ok();
        }) == QDialog::Accepted);
  CHECK(g_boxes->texts.isEmpty());
  CHECK(r.stored("Settings/mod_directory").toString() == "Q:/offline/mods");
  // opened and untouched: the offline drive doesn't stop OK either
  r.d.reset();
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.ok();
        }) == QDialog::Accepted);
  CHECK(g_boxes->texts.isEmpty());
  CHECK(r.stored("Settings/mod_directory").toString() == "Q:/offline/mods");
}

void baseFolder()
{
  Rig r;
  // a base that can't be made: said, and nothing saved
  kit::write(r.dir + "/afile", "x");
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("baseDirEdit")->setText(native(r.dir + "/afile/base"));
          r.box("compactBox")->toggle();
          r.ok();
          CHECK(r.d->isVisible());
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(g_boxes->said("This folder can't be created"));
  CHECK(!r.has("Settings/base_directory"));
  // a relative one is refused by the page
  r.d.reset();
  g_boxes->texts.clear();
  r.exec([&] {
    r.page("pathsTab");
    r.edit("baseDirEdit")->setText("somewhere");
    r.ok();
    CHECK(r.d->isVisible());
    r.cancel();
  });
  CHECK(g_boxes->said("isn't a full path") && !r.has("Settings/base_directory"));
  // a new base: made, asked about the mods (they follow the base) and saved
  const QString base = r.dir + "/new base/deeper";
  r.d.reset();
  g_boxes->texts.clear();
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("baseDirEdit")->setText("  " + native(base) + "  ");
          r.ok();
        }) == QDialog::Accepted);
  CHECK(g_boxes->said("Every profile uses the mods folder"));
  CHECK(r.stored("Settings/base_directory").toString() == base);
  CHECK(QDir(base + "/mods").exists() && QDir(base + "/profiles").exists());
}

// A successful base change must leave every dependent folder usable.
void blockedStorage()
{
  Rig r;
  const QString base = r.dir + "/candidate";
  kit::write(base + "/mods", "file");
  const bool compact = r.settings->interface().compactDownloads();
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.box("compactBox")->toggle();
          r.page("pathsTab");
          r.edit("baseDirEdit")->setText(native(base));
          r.ok();
          CHECK(r.d->isVisible());
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(g_boxes->said("This folder can't be created"));
  CHECK(!r.has("Settings/base_directory") && !r.has("Settings/mod_directory"));
  CHECK(r.settings->interface().compactDownloads() == compact);
  CHECK(kit::read(base + "/mods") == "file");

  // Clearing an explicit path means the default, even if a file blocks it.
  r.d.reset();
  kit::write(r.dir + "/mods", "keep");
  r.settings->paths().setMods(r.dir + "/external");
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->clear();
          r.ok();
          CHECK(r.d->isVisible());
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(r.settings->paths().mods() == r.dir + "/external");
  CHECK(kit::read(r.dir + "/mods") == "keep");
  CHECK(QFile::remove(r.dir + "/mods"));
  r.d.reset();
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->clear();
          r.ok();
        }) == QDialog::Accepted);
  CHECK(!r.has("Settings/mod_directory") && QDir(r.dir + "/mods").exists());
}

// a drive's root keeps its backslash: "Q:" would be the drive's current folder
void driveRootTyped()
{
  Rig r;
  r.make();
  r.page("pathsTab");
  auto* edit = r.edit("downloadDirEdit");
  const auto typed = [&](const QString& text) {
    edit->setText(text);
    emit edit->editingFinished();
    return edit->text();
  };
  CHECK(typed("Q:\\") == "Q:\\");
  CHECK(typed("Q:\\\\ ") == "Q:\\");
  CHECK(typed("Q:/") == "Q:\\");
  CHECK(typed("Q:\\downloads\\") == "Q:\\downloads");
}

// %base_dir% is the variable too, whatever the case
void lowerCaseBaseVariable()
{
  Rig r;
  g_boxes->answers = {QMessageBox::Yes};
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->setText("%base_dir%\\elsewhere");
          r.ok();
        }) == QDialog::Accepted);
  CHECK(r.settings->paths().mods() == r.dir + "/elsewhere");
  CHECK(QDir(r.dir + "/elsewhere").exists());
  CHECK(!QDir("%base_dir%").exists());  // nothing made in the working folder
}

// "Reset window geometries" asks to restart once Settings saved; refused or cancelled, no
// restart is left pending
void restartFromInside()
{
  Rig r;
  r.make();
  const auto reset = [&] {
    r.page("workaroundTab");
    g_boxes->pressText = {"Restart Mod Organizer"};
    r.button("resetGeometryBtn")->click();
  };
  CHECK(r.exec([&] {
          reset();
        }) == QDialog::Accepted);
  CHECK(r.d->exitNeeded().testFlag(Exit::Restart) && r.d->restartConfirmed());
  r.d.reset();
  CHECK(r.exec([&] {
          r.page("pathsTab");
          r.edit("modDirEdit")->setText("relative");
          reset();
          CHECK(r.d->isVisible());  // the folder is refused
          CHECK(r.d->restartConfirmed());
          r.cancel();
        }) == QDialog::Rejected);
  CHECK(r.d->exitNeeded() == Exit::None && !r.d->restartConfirmed());
}

// ---- Appearance

void themeChoice()
{
  Rig r;
  r.bethesda();
  r.settings->interface().setStyleName("dark.qss");
  QSignalSpy style(r.settings.get(), &Settings::styleChanged);
  const auto pick = [&](const QString& data) {
    auto* box = r.combo("styleBox");
    box->setCurrentIndex(box->findData(data));
    emit box->activated(box->currentIndex());
  };
  r.exec([&] {
    r.page("themeTab");
    auto* box = r.combo("styleBox");
    CHECK(box->findData("Light.qss") >= 0 && box->findData("dark.qss") >= 0 &&
          box->findData(UserTheme::oledChoice()) >= 0 &&
          box->findData("Ember.qss") >= 0);
    CHECK(box->itemText(box->findData("Ember.qss")) == "Ember (on Dark)");
    CHECK(box->currentData().toString() == "dark.qss");
    CHECK(!r.buttonText("Edit theme…")->isEnabled());  // built in
    pick("Light.qss");
    r.button("resetColorsBtn")->click();
    r.cancel();
  });
  CHECK(r.settings->interface().styleName().value_or("") == "dark.qss");
  CHECK(style.isEmpty() && ColorTable::reset == 1 && ColorTable::committed == 0);
  CHECK(ColorTable::loaded == 1);

  r.d.reset();
  r.exec([&] {
    r.page("themeTab");
    pick(UserTheme::oledChoice());
    r.ok();
  });
  CHECK(r.settings->interface().styleName().value_or("") == "dark.qss");
  CHECK(r.settings->interface().oledBackground() && style.size() == 1);
  CHECK(ColorTable::committed == 1);
  r.d.reset();
  r.exec([&] {
    r.page("themeTab");
    CHECK(r.combo("styleBox")->currentData().toString() == UserTheme::oledChoice());
    pick("Ember.qss");
    CHECK(r.buttonText("Edit theme…")->isEnabled());
    r.ok();
  });
  CHECK(r.settings->interface().styleName().value_or("") == "Ember.qss");
  CHECK(!r.settings->interface().oledBackground() && style.size() == 2);

  // a stored theme whose file is gone: OK without choosing keeps it
  r.d.reset();
  r.settings->interface().setStyleName("Gone.qss");
  style.clear();
  r.exec([&] {
    r.page("themeTab");
    r.ok();
  });
  CHECK(r.settings->interface().styleName().value_or("") == "Gone.qss");
  CHECK(style.isEmpty());
}

void ownThemes()
{
  Rig r;
  r.settings->interface().setStyleName("Ember.qss");
  r.settings->interface().setOledBackground(true);
  QSignalSpy style(r.settings.get(), &Settings::styleChanged);
  r.exec([&] {
    r.page("themeTab");
    r.buttonText("Open themes folder")->click();
    CHECK(g_explored.size() == 1 && g_explored[0].endsWith("/stylesheets"));
    // the editor cancelled: nothing changes
    r.buttonText("Edit theme…")->click();
    CHECK(ThemeEditorDialog::opened == 1 && ThemeEditorDialog::edited == "Ember.qss" &&
          ThemeEditorDialog::inUse == "Ember.qss");
    CHECK(r.settings->interface().styleName().value_or("") == "Ember.qss");
    ThemeEditorDialog::saves = "Mine.qss";
    r.buttonText("New theme…")->click();
    CHECK(ThemeEditorDialog::edited.isEmpty());
    CHECK(r.combo("styleBox")->currentData().toString() == "Mine.qss");
    CHECK(r.buttonText("Edit theme…")->isEnabled());
    r.cancel();
  });
  // saved by the editor: kept whatever Settings does next
  CHECK(r.settings->interface().styleName().value_or("") == "Mine.qss");
  CHECK(!r.settings->interface().oledBackground() && style.size() == 1);
  QFile::remove(g_app + "/stylesheets/Mine.qss");
}

void displayAndToolbar()
{
  Rig r;
  QMainWindow* main = r.mainWindow();
  auto* toolbar     = main->findChild<QToolBar*>("toolBar");
  auto* dock        = main->findChild<QDockWidget*>("logDock");
  const auto change = [&] {
    r.page("themeTab");
    auto* scale = r.combo("interfaceScaleBox");
    scale->setCurrentIndex(scale->findData(125));
    r.box("greyscaleTextBox")->setChecked(true);
    r.box("quickInterfaceBox")->setChecked(true);
    auto* animations = r.combo("animationLevelBox");
    CHECK(animations->count() == 4);
    animations->setCurrentIndex(0);
    auto* size = r.combo("toolbarIconSizeCombo");
    CHECK(size->currentData().toSize() == QSize(20, 20));
    size->setCurrentIndex(2);
    r.combo("toolbarButtonStyleCombo")->setCurrentIndex(0);
    CHECK(r.box("statusBarVisibleBox")->isChecked() &&
          r.box("logPanelVisibleBox")->isChecked());
    r.box("logPanelVisibleBox")->setChecked(false);
  };
  r.exec([&] {
    change();
    r.cancel();
  });
  CHECK(GlobalSettings::interfaceScale() == 100 && !g_quick &&
        !GlobalSettings::greyscaleText());
  CHECK(toolbar->iconSize() == QSize(20, 20) && !dock->isHidden());
  CHECK(MessageDialog::shown.isEmpty());

  r.d.reset();
  r.exec([&] {
    change();
    r.ok();
  });
  CHECK(GlobalSettings::interfaceScale() == 125 && g_quick &&
        GlobalSettings::greyscaleText());
  CHECK(MessageDialog::shown.size() == 1);  // one notice for all that needs a restart
  CHECK(r.settings->interface().animationLevel() ==
        FluentMotion::levelKey(FluentMotion::Level::Off));
  CHECK(toolbar->iconSize() == QSize(28, 28) &&
        toolbar->toolButtonStyle() == Qt::ToolButtonIconOnly);
  CHECK(dock->isHidden() && !main->statusBar()->isHidden());

  // unchanged: no notice; a size and style of its own are listed and kept; a panel the
  // user didn't touch isn't closed
  r.d.reset();
  MessageDialog::shown.clear();
  toolbar->setIconSize(QSize(33, 33));
  toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  r.exec([&] {
    r.page("themeTab");
    CHECK(r.combo("toolbarIconSizeCombo")->currentData().toSize() == QSize(33, 33));
    CHECK(r.combo("toolbarButtonStyleCombo")->currentText() == "Current custom style");
    r.box("statusBarVisibleBox")->setChecked(false);
    dock->show();
    r.ok();
  });
  CHECK(MessageDialog::shown.isEmpty());
  CHECK(toolbar->iconSize() == QSize(33, 33) &&
        toolbar->toolButtonStyle() == Qt::ToolButtonTextUnderIcon);
  CHECK(!dock->isHidden() && main->statusBar()->isHidden());

  // without a main window the toolbar card is off
  r.d.reset();
  r.window.reset();
  r.exec([&] {
    r.page("themeTab");
    CHECK(!r.w<QGroupBox>("toolbarViewGroup")->isEnabled());
    r.ok();
  });
}

// ---- Nexus

APIUserAccount account(const QString& name)
{
  APIUserAccount a;
  a.apiKey("test-key").id("42").name(name).type(APIUserAccountTypes::Premium);
  APILimits limits;
  limits.maxDailyRequests = 2500;
  limits.remainingDailyRequests = 2000;
  limits.maxHourlyRequests = 100;
  limits.remainingHourlyRequests = 90;
  a.limits(limits);
  return a;
}

QStringList lines(QListWidget* list)
{
  QStringList out;
  for (int i = 0; i < list->count(); ++i) {
    out << list->item(i)->text();
  }
  return out;
}

void nexusAccount()
{
  Rig r;
  r.make();
  r.page("nexusTab");
  CHECK(r.w<QLabel>("nexusName")->text() == "N/A");
  CHECK((lines(r.w<QListWidget>("nexusLog")) == QStringList{"Not connected."}));
  CHECK(r.button("nexusConnect")->isHidden());  // no registered application
  CHECK(r.d->findChild<QPushButton*>("nexusOAuthSignIn") == nullptr);
  CHECK(r.button("nexusManualKey")->isEnabled() &&
        !r.button("nexusDisconnect")->isEnabled());
  r.d.reset();

  GlobalSettings::setNexusApiKey("test-key");
  r.nexus.account = account("Someone");
  r.make();
  r.page("nexusTab");
  CHECK(r.w<QLabel>("nexusName")->text() == "Someone");
  CHECK(r.w<QLabel>("nexusUserID")->text() == "42");
  CHECK(r.w<QLabel>("nexusDailyRequests")->text() == "2000/2500");
  CHECK(r.w<QLabel>("nexusHourlyRequests")->text() == "90/100");
  CHECK((lines(r.w<QListWidget>("nexusLog")) == QStringList{"Connected."}));
  CHECK(!r.button("nexusManualKey")->isEnabled() &&
        r.button("nexusDisconnect")->isEnabled());
  // Disconnect removes the key at once
  r.nexus.account = {};
  r.button("nexusDisconnect")->click();
  pump();
  CHECK(!GlobalSettings::hasNexusApiKey() && r.nexus.manager.keyCleared == 1);
  CHECK((lines(r.w<QListWidget>("nexusLog")) == QStringList{"Disconnected."}));
  CHECK(r.w<QLabel>("nexusName")->text() == "N/A");
  CHECK(r.button("nexusManualKey")->isEnabled() &&
        !r.button("nexusDisconnect")->isEnabled());
  r.d.reset();

  // offline: the account isn't checked, and says so
  GlobalSettings::setNexusApiKey("test-key");
  r.settings->network().setOfflineMode(true);
  r.make();
  r.page("nexusTab");
  CHECK(lines(r.w<QListWidget>("nexusLog")).join("").startsWith("Offline mode is on"));
}

// The manual key stays masked even before a Nexus account has been set up.
void nexusMaskedKey()
{
  NexusManualKeyDialog dialog(nullptr);
  auto* key = dialog.findChild<QLineEdit*>("key");
  CHECK(key != nullptr);
  if (!key) {
    return;
  }
  auto* ok = dialog.findChild<QDialogButtonBox*>("buttonBox")
                 ->button(QDialogButtonBox::Ok);
  CHECK(key->echoMode() == QLineEdit::Password);
  CHECK(!key->accessibleName().isEmpty());
  auto* label = dialog.findChild<QLabel*>("label_2");
  CHECK(label && label->buddy() == key);
  key->setText(" \r\n\t ");
  CHECK(!ok->isEnabled());
  key->setText("  fake \r\n key\t42 ");
  CHECK(ok->isEnabled());
  CHECK(!key->displayText().contains("fake"));
  ok->click();
  CHECK(dialog.result() == QDialog::Accepted && dialog.key() == "fakekey42");
}

void nexusManualKey()
{
  Rig r;
  r.make();
  r.page("nexusTab");
  auto* manual = r.button("nexusManualKey");
  auto* log    = r.w<QListWidget>("nexusLog");

  // closed without a key: nothing happens
  onModal("NexusManualKeyDialog", [](QDialog* d) {
    auto* box = d->findChild<QDialogButtonBox*>("buttonBox");
    CHECK(!box->button(QDialogButtonBox::Ok)->isEnabled());
    d->reject();
  });
  manual->click();
  CHECK(NexusKeyValidator::last == nullptr);

  const auto enter = [&](std::function<void(QDialog*)> fill) {
    onModal("NexusManualKeyDialog", [fill](QDialog* d) {
      fill(d);
      auto* ok = d->findChild<QDialogButtonBox*>("buttonBox")
                     ->button(QDialogButtonBox::Ok);
      CHECK(ok->isEnabled());
      ok->click();
    });
    manual->click();
    pump();
  };
  // pasted with the line break and spaces a selection brings along
  enter([](QDialog* d) {
    auto* key = d->findChild<QLineEdit*>("key");
    d->findChild<QPushButton*>("openBrowser")->click();
    QApplication::clipboard()->setText("something");
    d->findChild<QPushButton*>("paste")->click();
    CHECK(key->text() == "something");
    CHECK(!key->displayText().contains("something"));
    d->findChild<QPushButton*>("clear")->click();
    CHECK(key->text().isEmpty());
    QApplication::clipboard()->setText(" abc def\n");
    d->findChild<QPushButton*>("paste")->click();
    QApplication::clipboard()->clear();
    d->findChild<QPushButton*>("paste")->click();  // nothing to paste: kept
  });
  CHECK(g_browsed.size() == 1 && g_browsed[0].contains("nexusmods.com"));
  NexusKeyValidator* v = NexusKeyValidator::last;
  CHECK(v != nullptr && (v->keys == QStringList{"abcdef"}));
  if (v == nullptr) {
    return;
  }
  CHECK(lines(log).last() == "Checking API key...");
  CHECK(manual->isEnabled() && manual->text() == "Cancel");
  CHECK(!r.button("nexusDisconnect")->isEnabled());
  // the button cancels while it checks
  manual->click();
  pump();
  CHECK(!v->active && manual->text() == "Enter API key manually");
  CHECK(lines(log).last() == "Cancelled" && !GlobalSettings::hasNexusApiKey());

  // refused
  enter([](QDialog* d) {
    d->findChild<QLineEdit*>("key")->setText("bad");
  });
  v->answer(ValidationAttempt::HardError, "Nexus refused the key", {});
  CHECK(lines(log).last() == "Nexus refused the key");
  enter([](QDialog* d) {
    d->findChild<QLineEdit*>("key")->setText("bad");
  });
  v->answer(ValidationAttempt::SoftError, "", {});
  CHECK(lines(log).last() == "Unknown error" && !GlobalSettings::hasNexusApiKey());

  // accepted: stored and applied at once
  enter([](QDialog* d) {
    d->findChild<QLineEdit*>("key")->setText("test-key");
  });
  r.nexus.account = account("Someone");
  v->answer(ValidationAttempt::Success, "", account("Someone"));
  pump();
  CHECK(GlobalSettings::hasNexusApiKey());
  CHECK((r.nexus.manager.linked == QStringList{"Someone"}));
  CHECK(lines(log).last() == "Linked with Nexus successfully.");
  CHECK(r.w<QLabel>("nexusName")->text() == "Someone");
  CHECK(!manual->isEnabled() && r.button("nexusDisconnect")->isEnabled());

  // Windows can't keep it: said
  r.button("nexusDisconnect")->click();
  enter([](QDialog* d) {
    d->findChild<QLineEdit*>("key")->setText("test-key");
  });
  g_credentialFails = true;
  v->answer(ValidationAttempt::Success, "", account("Someone"));
  CHECK(lines(log).last() == "Failed to set API key");
  g_credentialFails = false;
}

void nexusSignIn()
{
  NexusOAuth::s_available = true;
  {
    Rig r;
    r.make();
    r.page("nexusTab");
    auto* signIn  = r.button("nexusOAuthSignIn");
    auto* manual  = r.button("nexusManualKey");
    auto* log     = r.w<QListWidget>("nexusLog");
    NexusOAuth& o = r.nexus.manager.m_oauth;
    signIn->click();
    CHECK(o.starts == 1 && signIn->text() == "Cancel" && !manual->isEnabled());
    emit o.signInProgress("Waiting for the browser");
    CHECK(lines(log).last() == "Waiting for the browser");
    // Cancel
    signIn->click();
    CHECK(o.cancels == 1 && lines(log).last() == "Sign-in cancelled.");
    CHECK(signIn->text() == "Sign in with Nexus Mods" && manual->isEnabled());

    // signed in: the account is checked, then applied
    signIn->click();
    o.finish(true, "");
    NexusKeyValidator* v = NexusKeyValidator::last;
    CHECK(v != nullptr && v->signInChecks == 1);
    if (v != nullptr) {
      CHECK(lines(log).last() == "Checking the Nexus account...");
      r.nexus.account = account("Signed");
      v->answer(ValidationAttempt::Success, "", account("Signed"));
      pump();
      CHECK(lines(log).last() == "Signed in to Nexus Mods as Signed.");
      CHECK((r.nexus.manager.linked == QStringList{"Signed"}));
      CHECK(!GlobalSettings::hasNexusApiKey());  // no key is stored
      // an account that can't be read: its tokens aren't kept
      o.session = false;
      emit o.sessionChanged();
      signIn->click();
      o.finish(true, "");
      v->answer(ValidationAttempt::HardError, "No account", {});
      CHECK(o.signOuts == 1 && lines(log).last() == "No account");

      // a key entered by hand ends the sign-in
      o.session = true;
      emit o.sessionChanged();
      o.session = false;
      emit o.sessionChanged();
      onModal("NexusManualKeyDialog", [&](QDialog* d) {
        d->findChild<QLineEdit*>("key")->setText("test-key");
        d->findChild<QDialogButtonBox*>("buttonBox")
            ->button(QDialogButtonBox::Ok)
            ->click();
      });
      manual->click();
      o.session = true;
      v->answer(ValidationAttempt::Success, "", account("Keyed"));
      CHECK(o.signOuts == 2 && !o.session);
    }

    // signing out with a stored key: the key is used again
    o.session = true;
    emit o.sessionChanged();
    CHECK(r.button("nexusDisconnect")->isEnabled() ||
          GlobalSettings::hasNexusCredentials());
    r.button("nexusDisconnect")->setEnabled(true);
    r.button("nexusDisconnect")->click();
    CHECK(!o.session && r.nexus.manager.storedChecks == 1);
    CHECK(GlobalSettings::hasNexusApiKey());
    CHECK(lines(log).last() ==
          "Signed out of Nexus Mods. The stored API key is used again.");
    // and without one
    GlobalSettings::clearNexusApiKey();
    o.session = true;
    r.button("nexusDisconnect")->setEnabled(true);
    r.button("nexusDisconnect")->click();
    CHECK(lines(log).last() == "Disconnected." && r.nexus.manager.storedChecks == 1);

    // a sign-in another page started isn't this one's to report
    const int shown = log->count();
    o.finish(false, "elsewhere");
    CHECK(log->count() == shown);

    // a failed one says why
    signIn->click();
    o.finish(false, "Nexus said no");
    CHECK(lines(log).last() == "Nexus said no" && signIn->isEnabled());

    // Settings closed while the browser waits: the sign-in ends with it
    signIn->click();
    CHECK(o.active);
    const int cancels = o.cancels;
    r.d.reset();
    CHECK(o.cancels == cancels + 1 && !o.active);
  }
  NexusOAuth::s_available = false;
}

QString storedServer(Rig& r, const QString& name)
{
  for (const auto& s : r.settings->network().servers()) {
    if (s.name() == name) {
      return QString::number(s.preferred());
    }
  }
  return "missing";
}

// "Connect to Nexus" (the browser's sign-on through Nexus' web socket), which a build
// with a registered application shows: this one has none, so the button is handed to
// the page here
void nexusSingleSignOn()
{
  Rig r;
  QWidget parent;
  QPushButton connectButton(&parent), disconnectButton(&parent), manualButton(&parent);
  QListWidget log(&parent);
  NexusConnectionUI ui(&parent, r.settings.get(), &connectButton, &disconnectButton,
                       &manualButton, &log);
  CHECK(connectButton.isHidden());
  ui.*reach(ConnectButton{}) = &connectButton;

  log.addItem("older");
  ui.connect();
  NexusSSOLogin* sso = NexusSSOLogin::last;
  CHECK(sso != nullptr && sso->starts == 1);
  if (sso == nullptr) {
    return;
  }
  CHECK(log.count() == 0);
  // while it waits: Cancel, and no other way in
  CHECK(connectButton.isEnabled() && connectButton.text() == "Cancel");
  CHECK(!manualButton.isEnabled() && !disconnectButton.isEnabled());
  sso->stateChanged(NexusSSOLogin::ConnectingToSSO, "Connecting\nStill connecting");
  CHECK((lines(&log) == QStringList{"Connecting", "Still connecting"}));
  // the button cancels; the end of it adds no line
  ui.connect();
  CHECK(sso->cancels == 1 && sso->starts == 1 && log.count() == 2);
  CHECK(connectButton.text() == "Connect to Nexus" && manualButton.isEnabled());

  // again, and the key arrives: it is checked
  ui.connect();
  CHECK(NexusSSOLogin::last == sso && sso->starts == 2);
  sso->active = false;
  sso->keyChanged("the-key");
  NexusKeyValidator* v = NexusKeyValidator::last;
  CHECK(v != nullptr && v->keys == QStringList{"the-key"});
  CHECK(lines(&log).mid(0, 2) ==
        (QStringList{"Received API key.", "Checking API key..."}));
  if (v != nullptr) {
    v->active = false;
  }
  // no key: what was stored goes, a Nexus sign-in with it
  GlobalSettings::setNexusApiKey("test-key");
  r.nexus.manager.m_oauth.session = true;
  const int cleared               = r.nexus.manager.keyCleared;
  sso->keyChanged(QString());
  CHECK(!GlobalSettings::hasNexusApiKey());
  CHECK(r.nexus.manager.m_oauth.signOuts == 1 && !r.nexus.manager.m_oauth.session);
  CHECK(r.nexus.manager.keyCleared == cleared + 1);

  // before the Nexus interface exists there is no sign-in to start
  NexusInterface::current = nullptr;
  ui.signIn();
  CHECK(r.nexus.manager.m_oauth.starts == 0);
  NexusInterface::current = &r.nexus;
}

// a server of the lists that isn't stored, and the cards around a group that isn't in a
// layout
void nexusOddities()
{
  Rig r;
  {
    ServerList servers;
    servers.add(ServerInfo("Paris", false, QDate::currentDate(), 1, {}));
    r.settings->network().updateServers(servers);
  }
  r.exec([&] {
    r.page("nexusTab");
    r.w<QListWidget>("knownServersList")->addItem("Gone");
    r.w<QListWidget>("knownServersList")
        ->item(r.w<QListWidget>("knownServersList")->count() - 1)
        ->setData(Qt::UserRole, "Gone");
    auto* preferred = new QListWidgetItem("Lost", r.w<QListWidget>("preferredServersList"));
    preferred->setData(Qt::UserRole, "Lost");
    kit::logLines().clear();
    r.ok();
  });
  CHECK(kit::logHas("setting preferred to 0, server 'Gone' not found", false));
  CHECK(kit::logHas("server 'Lost' not found", false));
  // the first of the two preferred
  CHECK(storedServer(r, "Paris") == "2");

  QWidget page;
  CHECK(findContainingLayout(nullptr, &page) == nullptr);
  // no group, one without a parent, a parent without a layout, a group outside it
  CHECK(wrapNexusGroupInCard(nullptr, "c", "h", "i", "n", "f") == nullptr);
  QGroupBox alone("Alone");
  CHECK(wrapNexusGroupInCard(&alone, "c", "h", "i", "n", "f") == &alone);
  auto* inBare = new QGroupBox("Bare", &page);
  CHECK(wrapNexusGroupInCard(inBare, "c", "h", "i", "n", "f") == inBare);
  new QVBoxLayout(&page);
  CHECK(wrapNexusGroupInCard(inBare, "c", "h", "i", "n", "f") == inBare);
  CHECK(inBare->title() == "Bare" && page.findChild<QWidget*>("c") == nullptr);
}

void nexusOptionsAndServers()
{
  Rig r;
  {
    ServerList servers;
    const QDate today = QDate::currentDate();
    servers.add(ServerInfo("CDN", false, today, 0, {}));
    servers.add(ServerInfo("Paris", false, today, 1, {2000000}));
    servers.add(ServerInfo("Amsterdam", false, today, 2, {}));
    servers.add(ServerInfo("Chicago", false, today, 0, {}));
    r.settings->network().updateServers(servers);
  }
  const char* boxes[] = {"endorsementBox", "trackedBox", "categoryMappingsBox",
                         "hideAPICounterBox"};
  std::map<QString, bool> before;
  const auto move = [&] {
    r.page("nexusTab");
    for (const char* name : boxes) {
      before[name] = r.box(name)->isChecked();
      r.box(name)->toggle();
    }
    auto* preferred = r.w<QListWidget>("preferredServersList");
    auto* known     = r.w<QListWidget>("knownServersList");
    CHECK(preferred->count() == 2 && known->count() == 2);
    CHECK(preferred->item(0)->text() == "Amsterdam");
    CHECK(preferred->item(1)->text().startsWith("Paris ("));
    CHECK(!known->findItems("CDN (automatic)", Qt::MatchExactly).isEmpty());
    // Chicago to the top, Amsterdam out
    QListWidgetItem* chicago =
        known->takeItem(known->row(known->findItems("Chicago", Qt::MatchExactly)[0]));
    preferred->insertItem(0, chicago);
    known->addItem(preferred->takeItem(1));
  };
  r.exec([&] {
    move();
    r.cancel();
  });
  CHECK(storedServer(r, "Amsterdam") == "2" && storedServer(r, "Chicago") == "0");
  r.d.reset();
  r.exec([&] {
    move();
    r.ok();
  });
  CHECK(storedServer(r, "Chicago") == "2");
  CHECK(storedServer(r, "Paris") == "1");
  CHECK(storedServer(r, "Amsterdam") == "0");
  CHECK(storedServer(r, "CDN") == "0");
  CHECK(r.settings->nexus().endorsementIntegration() != before["endorsementBox"]);
  CHECK(r.settings->nexus().trackedIntegration() != before["trackedBox"]);
  CHECK(r.settings->nexus().categoryMappings() != before["categoryMappingsBox"]);
  CHECK(r.settings->interface().hideAPICounter() != before["hideAPICounterBox"]);
}

void nexusCache()
{
  Rig r;
  const QString cache = r.dir + "/webcache";
  kit::write(cache + "/a.dat", "a");
  kit::write(cache + "/sub/b.dat", "b");
  r.settings->paths().setCache(cache);
  r.make();
  r.page("nexusTab");
  auto* clear = r.button("clearCacheButton");
  // No (the default): nothing is touched
  clear->click();
  CHECK(g_boxes->said("Move everything in this folder to the Recycle Bin?"));
  CHECK(g_removed.isEmpty() && r.nexus.cacheCleared == 0);
  g_boxes->answers = {QMessageBox::Yes};
  clear->click();
  g_removed.sort();
  CHECK((g_removed == QStringList{cache + "/a.dat", cache + "/sub"}));
  CHECK(r.nexus.cacheCleared == 1);
  // some that stay are logged
  kit::logLines().clear();
  g_removeFails    = true;
  g_boxes->answers = {QMessageBox::Yes};
  clear->click();
  CHECK(kit::logHas("item(s) still in"));
  g_removeFails = false;

  // a cache folder that holds the instance's data is never emptied
  for (const QString& folder : {r.dir, QFileInfo(r.dir).absolutePath()}) {
    r.settings->paths().setCache(folder);
    g_removed.clear();
    g_boxes->texts.clear();
    g_boxes->answers = {QMessageBox::Yes};
    const int before = r.nexus.cacheCleared;
    clear->click();
    CHECK(g_boxes->said("also holds this instance's mods"));
    CHECK(g_removed.isEmpty() && r.nexus.cacheCleared == before + 1);
  }
}

// a drive's root as the cache folder, with the instance on that drive: never emptied
void nexusCacheOnADriveRoot()
{
  // a drive this PC doesn't have; nothing is removed either way (a stand-in)
  CHECK(!QDir("Q:/").exists());
  Rig r;
  r.make();
  r.page("nexusTab");
  r.settings->paths().setBase("Q:/instance");
  r.settings->paths().setCache("Q:/");
  g_boxes->answers = {QMessageBox::Yes};
  r.button("clearCacheButton")->click();
  CHECK(g_boxes->said("also holds this instance's mods"));
  CHECK(g_removed.isEmpty() && r.nexus.cacheCleared == 1);
}

void nxmHandler()
{
  Rig r;
  r.make();
  r.page("nexusTab");
  const QString helper = g_app + "/nxmhandler.exe";
  QFile::remove(helper);
  r.button("associateButton")->click();
  CHECK(g_boxes->said("Failed to start the helper application"));
  CHECK(MessageDialog::shown.isEmpty());
  // the tests' harmless program in its place
  CHECK(QFile::copy(g_app + "/../../runs/fixtures/tool.exe", helper));
  g_boxes->texts.clear();
  r.button("associateButton")->click();
  CHECK(g_boxes->texts.isEmpty() && MessageDialog::shown.size() == 1);
  pump(300);
  QFile::remove(helper);
}

// ---- Plugins

QTreeWidgetItem* row(QTreeWidget* tree, const QString& name)
{
  const auto found =
      tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive, 0);
  return found.isEmpty() ? nullptr : found.first();
}

// the plugins of a game, as MO2 registers them
struct Plugins
{
  Plugin check{"Basic diagnosis plugin",
               {{"check_font", "Looks for missing fonts", true},
                {"check_missingmasters", "Masters", true},
                {"maxCount", "How many", 5},
                {"silent", "", false},
                {"BSA_label", "", QString("x")}}};
  Plugin parent{"Parent", {{"prefer", "", false}}};
  Plugin child{"Child", {{"shown", "A child's option", true}}};
  Plugin core{"Core"};
  Plugin broken{"Broken"};
  Plugin base{"Base"};
  Plugin needy{"Needs Base"};
  Plugin proxy{"Python Proxy"};
  Plugin script{"A Script", {{"silent", "", true}}};
  Plugin bsa{"BSA Extractor"};
  Plugin ini{"INI Editor"};
  Plugin bain{"BAIN Installer"};
  Game other;

  void add(Rig& r)
  {
    other.m_id = "Other Game";
    auto& s    = r.settings->plugins();
    for (IPlugin* p : std::initializer_list<IPlugin*>{
             &check, &parent, &child, &core, &broken, &base, &needy, &proxy, &script,
             &bsa, &ini, &bain, &r.game, &other}) {
      s.registerPlugin(p);
    }
    r.plugins.interfaces[&r.game]  = "Game";
    r.plugins.interfaces[&other]   = "Game";
    r.plugins.interfaces[&bain]    = "Installer";
    r.plugins.interfaces[&proxy]   = "Proxy";
    r.plugins.proxies              = {&proxy};
    r.plugins.requirements(&parent).m_children = {&child};
    r.plugins.requirements(&child).m_master    = &parent;
    r.plugins.requirements(&core).m_core       = true;
    r.plugins.requirements(&broken).m_problems = {
        IPluginRequirement::Problem("needs another game")};
    r.plugins.requirements(&base).m_dependents  = {&needy};
    r.plugins.requirements(&proxy).m_proxied    = {&script};
    r.plugins.requirements(&proxy).m_dependents = {&script};
    r.plugins.requirements(&script).m_proxy     = &proxy;
  }
};

void pluginList()
{
  Plugins p;
  {
    Rig r;
    r.bethesda();
    p.add(r);
    r.settings->plugins().setBlacklist({"bad.dll", "worse.dll"});
    r.make();
    r.page("pluginsTab");
    auto* tree = r.w<QTreeWidget>("pluginsList");
    for (const QString name : {"Basic diagnosis plugin", "Parent", "Child", "Core",
                               "BSA Extractor", "INI Editor", "BAIN Installer",
                               "Fake Skyrim"}) {
      CHECK(row(tree, name) != nullptr && !row(tree, name)->isHidden());
    }
    CHECK(row(tree, "Child")->parent() == row(tree, "Parent"));
    // what has nothing to do with this game isn't listed
    CHECK(row(tree, "Other Game")->isHidden() && row(tree, "Broken")->isHidden());
    CHECK(row(tree, "Diagnose")->isHidden());  // an empty group
    CHECK(r.w<QListWidget>("pluginBlacklist")->count() == 2);
    // the filter: a plugin or one under it
    auto* filter = r.edit("pluginFilterEdit");
    filter->setText("chi");
    pump(400);
    CHECK(!row(tree, "Parent")->isHidden() && row(tree, "Core")->isHidden());
    CHECK(tree->currentItem() == row(tree, "Parent"));
    filter->setText("nothing at all");
    pump(400);
    CHECK(!r.w<QLabel>("noPluginLabel")->isHidden() &&
          r.w<QTreeWidget>("pluginSettingsList")->isHidden());
    filter->clear();
    pump(400);
    CHECK(r.w<QLabel>("noPluginLabel")->isHidden());
    // details of the one chosen
    tree->setCurrentItem(row(tree, "Basic diagnosis plugin"));
    CHECK(r.w<QLabel>("pluginDetailsName")->text() == "Basic diagnosis plugin");
    CHECK(r.w<QLabel>("pluginDetailsCaption")->text().startsWith("Author of Basic"));
    CHECK(r.w<QLabel>("descriptionLabel")->text() == "What Basic diagnosis plugin does");
    auto* options = r.w<QTreeWidget>("pluginSettingsList");
    QStringList names;
    for (int i = 0; i < options->topLevelItemCount(); ++i) {
      names << options->topLevelItem(i)->text(0);
    }
    CHECK(names.contains("Missing fonts") && names.contains("Missing masters"));
    CHECK(names.contains("Max count") && names.contains("BSA label"));
    CHECK(names.contains("Install without asking"));  // MO2's own plugin
    CHECK(row(options, "Missing fonts")->toolTip(0).startsWith("check_font"));
    // another plugin's "silent" keeps its own name
    tree->setCurrentItem(row(tree, "A Script"));
    CHECK(row(options, "Silent") != nullptr);
    // a group heading: no options, no switch
    tree->setCurrentItem(tree->topLevelItem(0)->parent() == nullptr
                             ? tree->topLevelItem(0)
                             : nullptr);
    CHECK(options->topLevelItemCount() == 0 && !options->isEnabled());
    CHECK(r.box("enabledCheckbox")->isHidden());
    // the game has no switch, a core plugin's can't be turned
    tree->setCurrentItem(row(tree, "Fake Skyrim"));
    CHECK(r.box("enabledCheckbox")->isHidden());
    tree->setCurrentItem(row(tree, "Core"));
    CHECK(!r.box("enabledCheckbox")->isHidden() &&
          !r.box("enabledCheckbox")->isEnabled() &&
          r.box("enabledCheckbox")->isChecked());
    tree->setCurrentItem(row(tree, "Child"));
    CHECK(!r.box("enabledCheckbox")->isHidden());
  }
  {
    // without plugins, archives or INI files they aren't listed
    Rig r;
    r.game.m_inis.clear();
    p.add(r);
    r.make();
    r.page("pluginsTab");
    auto* tree = r.w<QTreeWidget>("pluginsList");
    for (const QString name : {"BSA Extractor", "INI Editor", "BAIN Installer"}) {
      CHECK(row(tree, name)->isHidden());
    }
    tree->setCurrentItem(row(tree, "Basic diagnosis plugin"));
    CHECK(row(r.w<QTreeWidget>("pluginSettingsList"), "Missing masters") == nullptr);
  }
}

void pluginOptions()
{
  Plugins p;
  Rig r;
  p.add(r);
  r.settings->plugins().setBlacklist({"bad.dll", "worse.dll"});
  const auto change = [&] {
    r.page("pluginsTab");
    auto* tree    = r.w<QTreeWidget>("pluginsList");
    auto* options = r.w<QTreeWidget>("pluginSettingsList");
    tree->setCurrentItem(row(tree, "Basic diagnosis plugin"));
    row(options, "Max count")->setData(1, Qt::EditRole, 9);
    row(options, "Max count")->setData(1, Qt::DisplayRole, 9);
    // one click turns a switch
    auto* font             = row(options, "Missing fonts");
    const QModelIndex cell = options->model()->index(
        options->indexOfTopLevelItem(font), 1);
    const QPoint at = options->visualRect(cell).center();
    QTest::mouseClick(options->viewport(), Qt::LeftButton, {}, at);
    CHECK(font->data(1, Qt::EditRole).toBool() == false);
    // the option's name can't be edited
    CHECK(options->itemDelegateForColumn(0) != nullptr &&
          options->itemDelegateForColumn(0)->createEditor(
              options, QStyleOptionViewItem(),
              options->model()->index(0, 0)) == nullptr);
    options->grab();
    // a child's option
    tree->setCurrentItem(row(tree, "Child"));
    row(options, "Shown")->setData(1, Qt::EditRole, false);
    // and the one shown when OK is pressed
    tree->setCurrentItem(row(tree, "Parent"));
    row(options, "Try this installer first")->setData(1, Qt::EditRole, true);
    // Delete takes an entry off the blacklist
    auto* list = r.w<QListWidget>("pluginBlacklist");
    list->setCurrentItem(list->findItems("bad.dll", Qt::MatchExactly)[0]);
    list->setFocus();
    QTest::keyClick(list, Qt::Key_Delete);
    pump();
    CHECK(list->count() == 1);
  };
  auto& s = r.settings->plugins();
  r.window = std::make_unique<QMainWindow>();
  r.exec([&] {
    change();
    r.cancel();
  });
  CHECK(s.setting(p.check.name(), "maxCount").toInt() == 5);
  CHECK(s.setting(p.child.name(), "shown").toBool());
  CHECK(s.blacklist().size() == 2);
  r.d.reset();
  r.exec([&] {
    change();
    r.ok();
  });
  CHECK(s.setting(p.check.name(), "maxCount").toInt() == 9);
  CHECK(s.setting(p.check.name(), "check_font").toBool() == false);
  CHECK(s.setting(p.check.name(), "check_missingmasters").toBool());  // hidden, kept
  CHECK(s.setting(p.child.name(), "shown").toBool() == false);
  CHECK(s.setting(p.parent.name(), "prefer").toBool());
  CHECK((s.blacklist() == QSet<QString>{"worse.dll"}));
  CHECK(r.stored("Plugins/Basic%20diagnosis%20plugin\\maxCount").toInt() == 9 ||
        r.stored("Plugins/Basic diagnosis plugin/maxCount").toInt() == 9);
}

// chooses the plugin and clicks its switch
void toggle(Rig& r, const QString& name)
{
  auto* tree = r.w<QTreeWidget>("pluginsList");
  tree->setCurrentItem(row(tree, name));
  r.box("enabledCheckbox")->click();
  pump(10);
}

void pluginsOnAndOff()
{
  Plugins p;
  Rig r;
  p.add(r);
  const auto run = [&](std::function<void()> body, bool accept) {
    r.d.reset();
    r.plugins.changes.clear();
    r.exec([&] {
      r.page("pluginsTab");
      body();
      accept ? r.ok() : r.cancel();
    });
  };
  // nothing before OK, and Cancel drops it
  run(
      [&] {
        toggle(r, "Basic diagnosis plugin");
        CHECK(r.plugins.isEnabled(&p.check));
        auto* tree = r.w<QTreeWidget>("pluginsList");
        CHECK(row(tree, "Basic diagnosis plugin")->font(0).italic());
      },
      false);
  CHECK(r.plugins.changes.isEmpty() && r.plugins.isEnabled(&p.check));
  run(
      [&] {
        toggle(r, "Basic diagnosis plugin");
      },
      true);
  CHECK((r.plugins.changes == QStringList{"Basic diagnosis plugin off"}));
  CHECK(r.d->exitNeeded() == Exit::None);
  // on again
  run(
      [&] {
        toggle(r, "Basic diagnosis plugin");
      },
      true);
  CHECK(r.plugins.isEnabled(&p.check));
  // twice in one window is no change
  run(
      [&] {
        toggle(r, "Basic diagnosis plugin");
        toggle(r, "Basic diagnosis plugin");
      },
      true);
  CHECK(r.plugins.changes.isEmpty());

  // a plugin others need: asked, and they go with it
  run(
      [&] {
        g_boxes->texts.clear();
        g_boxes->answers = {QMessageBox::No};
        toggle(r, "Base");
        CHECK(g_boxes->said("Needs Base") && r.box("enabledCheckbox")->isChecked());
      },
      true);
  CHECK(r.plugins.changes.isEmpty());
  run(
      [&] {
        g_boxes->answers = {QMessageBox::Yes};
        toggle(r, "Base");
        auto* tree = r.w<QTreeWidget>("pluginsList");
        CHECK(row(tree, "Needs Base")->font(0).italic());
      },
      true);
  CHECK(!r.plugins.isEnabled(&p.base) && !r.plugins.isEnabled(&p.needy));
  r.plugins.disabled.clear();

  // off and on again before OK: the plugins that went with it come back too
  run(
      [&] {
        g_boxes->answers = {QMessageBox::Yes};
        toggle(r, "Base");
        toggle(r, "Base");
        auto* tree = r.w<QTreeWidget>("pluginsList");
        CHECK(!row(tree, "Needs Base")->font(0).italic());
      },
      true);
  CHECK(r.plugins.changes.isEmpty() && r.plugins.isEnabled(&p.needy));
  // one turned off by its own switch stays off
  run(
      [&] {
        toggle(r, "Needs Base");
        g_boxes->answers = {QMessageBox::Yes};
        toggle(r, "Base");
        toggle(r, "Base");
      },
      true);
  CHECK((r.plugins.changes == QStringList{"Needs Base off"}));
  r.plugins.disabled.clear();

  // the proxy of the managed game's plugin can't be turned off
  r.plugins.requirements(&r.game).m_proxy = &p.proxy;
  run(
      [&] {
        g_boxes->texts.clear();
        toggle(r, "Python Proxy");
        CHECK(g_boxes->said("can't be turned off") &&
              r.box("enabledCheckbox")->isChecked());
      },
      true);
  CHECK(r.plugins.changes.isEmpty());
  r.plugins.requirements(&r.game).m_proxy = nullptr;
  // another proxy says which plugins stop working, then needs a restart
  run(
      [&] {
        onModal("DisableProxyPluginDialog", [](QDialog* d) {
          CHECK(d->findChild<QTableWidget*>("requiredPlugins")->rowCount() == 1);
          d->findChild<QPushButton*>("noBtn")->click();
        });
        toggle(r, "Python Proxy");
        CHECK(r.box("enabledCheckbox")->isChecked());
      },
      true);
  CHECK(r.plugins.changes.isEmpty() && r.d->exitNeeded() == Exit::None);
  run(
      [&] {
        onModal("DisableProxyPluginDialog", [](QDialog* d) {
          d->findChild<QPushButton*>("yesBtn")->click();
        });
        g_boxes->answers = {QMessageBox::Yes};
        toggle(r, "Python Proxy");
      },
      true);
  CHECK(!r.plugins.isEnabled(&p.proxy) && !r.plugins.isEnabled(&p.script));
  CHECK(r.d->exitNeeded().testFlag(Exit::Restart));
}

void prepareProgramFolder()
{
  for (const char* name :
       {"organizer_de.qm", "organizer_es.qm", "organizer_zh_CN.qm",
        "organizer_zh_TW.qm", "revamped_de.qm", "revamped_cs.qm", "qt_de.qm",
        "notes.txt"}) {
    kit::write(g_app + "/translations/" + name, "x");
  }
  QDir(g_app + "/stylesheets").removeRecursively();
  kit::write(g_app + "/stylesheets/Light.qss", "");
  kit::write(g_app + "/stylesheets/dark.qss", "");
  kit::write(g_app + "/stylesheets/Ember.qss",
             "/* mo2r-theme\n   name: Ember\n   base: dark\n*/\n");
}

#include "settingsdialog_more.inc"
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("settingsdialog_test");
  g_root = kit::scratch("settingsdialog");
  g_app  = QCoreApplication::applicationDirPath();
  MOBase::TutorialManager::init(QString(), nullptr);  // the window is a tutorable one
  GlobalSettings::setApplicationDirectory(g_root + "/app");
  kit::write(g_root + "/app/portable.txt", "x");
  setCredentialPrefix("mo2r-settingsdialog-test_");
  prepareProgramFolder();
  QDir::setCurrent(g_root);  // a relative path made by mistake lands here
  Boxes boxes;
  g_boxes = &boxes;

  const std::pair<const char*, void (*)()> parts[] = {
      {"instanceOptions", instanceOptions},
      {"window", windowAndPages},
      {"game", optionsForTheGame},
      {"start", startingPage},
      {"general", generalPage},
      {"reset", resetDialogChoices},
      {"language", languageWithoutTranslation},
      {"driveroot", driveRootTyped},
      {"basevariable", lowerCaseBaseVariable},
      {"cacheroot", nexusCacheOnADriveRoot},
      {"modlist", modListPage},
      {"diagnostics", diagnosticsAndDeveloper},
      {"mods", modsFolderQuestion},
      {"otherpages", otherPagesAskNothing},
      {"base", baseFolder},
      {"blockedstorage", blockedStorage},
      {"restart", restartFromInside},
      {"theme", themeChoice},
      {"ownthemes", ownThemes},
      {"display", displayAndToolbar},
      {"account", nexusAccount},
      {"maskedkey", nexusMaskedKey},
      {"key", nexusManualKey},
      {"signin", nexusSignIn},
      {"sso", nexusSingleSignOn},
      {"nexusodd", nexusOddities},
      {"servers", nexusOptionsAndServers},
      {"cache", nexusCache},
      {"nxm", nxmHandler},
      {"pluginlist", pluginList},
      {"pluginoptions", pluginOptions},
      {"pluginsonoff", pluginsOnAndOff},
      {"english", englishByShortName},
      {"nobase", themesWithoutBase},
      {"barewindow", bareMainWindow},
      {"emptybase", emptiedBaseFolder},
      {"pluginodd", pluginOddRows},
      {"nogame", pluginsWithoutAGame}};
  const QByteArray only = qgetenv("MO2R_SD_ONLY");
  try {
    for (const auto& [name, part] : parts) {
      if (!only.isEmpty() && !only.split(',').contains(name)) {
        continue;
      }
      std::printf("-- %s\n", name);
      part();
    }
  } catch (const std::exception& e) {
    std::printf("FAIL: %s\n", e.what());
    return 1;
  }

  QDir(g_root).removeRecursively();
  return kit::finish("settingsdialog_test");
}

// MO2 Revamped: tests for settingsdialogpaths.cpp and settingsdialogworkarounds.cpp (not
// shipped), the Paths and Workarounds pages of Settings: which folders are refused, which are
// made, what the instance's ini holds afterwards (and what is left untouched), choosing the
// game, the Steam login (only a real change touches the saved password), the lists of
// programs, files and folders the virtual file system skips, and the two maintenance buttons.
// The real Settings on ini files in the temp folder and the real window layout
// (settingsdialog.ui); both pages' sources are part of this source (the file pickers are
// stand-ins), settingsutilities.cpp too with the Windows credentials kept in memory (the
// user's own are never read or written). The window around the pages and the back-dating of
// the archives are stand-ins.
// Build and run: coverage.ps1 -Only organizer -OnlyTests settingstabs_test
#include "settingsdialogpaths.h"
#include "settingsdialogworkarounds.h"

#include "circularuihelpers.h"
#include "eldenringsavesettings.h"
#include "fluenticons.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingstabs_game.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "spawn.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_settingsdialog.h"

#include <iplugingame.h>
#include <log.h>
#include <report.h>
#include <tutorialmanager.h>
#include <utility.h>

#include <QApplication>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTimer>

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
int g_credentialWrites = 0;  // writes and deletions asked for
bool g_credentialFails = false;
}  // namespace

BOOL testCredWrite(PCREDENTIALW cred, DWORD)
{
  ++g_credentialWrites;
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
  ++g_credentialWrites;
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

// ---- the file pickers

namespace
{
QString g_picked;
QStringList g_pickedFrom;  // where each picker was asked to start
QString g_filter;
}  // namespace

struct TestFileDialog
{
  static QString getExistingDirectory(QWidget*, const QString&, const QString& dir)
  {
    g_pickedFrom << dir;
    return g_picked;
  }
  static QString getOpenFileName(QWidget*, const QString&, const QString& dir,
                                 const QString& filter)
  {
    g_pickedFrom << dir;
    g_filter = filter;
    return g_picked;
  }
};

#define QFileDialog TestFileDialog
#include "settingsdialogpaths.cpp"
#include "settingsdialogworkarounds.cpp"
#undef QFileDialog

// ---- back-dating the archives

namespace
{
QStringList g_backdated;
}

namespace helper
{
bool backdateBSAs(QWidget*, const std::wstring& moPath, const std::wstring& dataPath)
{
  g_backdated << QString::fromStdWString(moPath) << QString::fromStdWString(dataPath);
  return true;
}
}  // namespace helper

// ---- the window around the pages

namespace
{
int g_accepted = 0;
}

SettingsDialog::SettingsDialog(PluginContainer* pluginContainer, Settings& settings,
                               QWidget* parent)
    : TutorableDialog("SettingsDialog", parent), ui(new Ui::SettingsDialog),
      m_settings(settings), m_exit(Exit::None), m_pluginContainer(pluginContainer)
{
  ui->setupUi(this);
}
SettingsDialog::~SettingsDialog()
{
  delete ui;
}
QWidget* SettingsDialog::parentWidgetForDialogs()
{
  return this;
}
void SettingsDialog::setExitNeeded(ExitFlags e)
{
  m_exit = e;
}
ExitFlags SettingsDialog::exitNeeded() const
{
  return m_exit;
}
int SettingsDialog::exec()
{
  return 0;
}
void SettingsDialog::accept()
{
  ++g_accepted;
}

SettingsTab::SettingsTab(Settings& s, SettingsDialog& d)
    : ui(d.ui), m_settings(s), m_dialog(d)
{}
SettingsTab::~SettingsTab() = default;
Settings& SettingsTab::settings()
{
  return m_settings;
}
SettingsDialog& SettingsTab::dialog()
{
  return m_dialog;
}
QWidget* SettingsTab::parentWidget()
{
  return m_dialog.parentWidgetForDialogs();
}

namespace
{
QString g_root;

class Game : public uitest::FakeGame
{
public:
  QString m_path;
  QString m_binary = "bin/x64/game.exe";
  QString m_short  = "skyrimse";
  Game() : FakeGame("Fake Game") {}
  QString gameShortName() const override { return m_short; }
  QString steamAPPId() const override { return "489830"; }
  QDir gameDirectory() const override { return QDir(m_path); }
  QDir dataDirectory() const override { return QDir(m_path + "/Data"); }
  QString binaryName() const override { return m_binary; }
};

// an instance in the temp folder with its settings, made anew each time
struct Instance_
{
  QString dir;
  Game game;
  std::unique_ptr<Settings> settings;
  std::unique_ptr<SettingsDialog> dialog;

  explicit Instance_(const QString& extra = {}, const QString& gameName = "skyrimse")
  {
    static int count = 0;
    dir              = g_root + "/instance" + QString::number(++count);
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    kit::write(dir + "/ModOrganizer.ini", ("[Settings]\n" + extra + "\n").toUtf8());
    kit::write(g_root + "/game/bin/x64/game.exe", "MZ");
    game.m_path  = g_root + "/game";
    game.m_short = gameName;
    qApp->setProperty("dataPath", dir);
    qApp->setProperty("managed_game",
                      QVariant::fromValue(static_cast<MOBase::IPluginGame*>(&game)));
    settings = std::make_unique<Settings>(dir + "/ModOrganizer.ini", false);
    settings->game().setPlugin(&game);
    dialog = std::make_unique<SettingsDialog>(nullptr, *settings);
    g_picked.clear();
    g_pickedFrom.clear();
  }

  QLineEdit* edit(const char* name) { return dialog->findChild<QLineEdit*>(name); }
  QCheckBox* box(const char* name) { return dialog->findChild<QCheckBox*>(name); }
  void click(const char* name) { dialog->findChild<QPushButton*>(name)->click(); }

  // what the ini holds for a key, once written
  QVariant stored(const QString& key)
  {
    settings->sync();
    QSettings s(dir + "/ModOrganizer.ini", QSettings::IniFormat);
    return s.value(key);
  }
  bool has(const QString& key) { return stored(key).isValid(); }
};

QString native(const QString& p)
{
  return QDir::toNativeSeparators(p);
}

const char* const FolderEdits[] = {"downloadDirEdit", "modDirEdit", "cacheDirEdit",
                                   "profilesDirEdit", "overwriteDirEdit"};
const char* const FolderKeys[]  = {
    "Settings/download_directory", "Settings/mod_directory", "Settings/cache_directory",
    "Settings/profiles_directory", "Settings/overwrite_directory"};

// ---- Paths

void pathsShownAndUnchanged(kit::DialogCloser& boxes)
{
  Instance_ i;
  PathsSettingsTab tab(*i.settings, *i.dialog);
  CHECK(i.edit("baseDirEdit")->text() == native(i.dir));
  CHECK(i.edit("managedGameDirEdit")->text() ==
        native(g_root + "/game/bin/x64/game.exe"));
  CHECK(i.edit("modDirEdit")->text().contains("%BASE_DIR%"));
  CHECK(!tab.baseChanged());
  CHECK(tab.validate());
  tab.update();
  // nothing changed: no folder keys, no base, no game path, no folders made
  for (const char* key : FolderKeys) {
    CHECK(!i.has(key));
  }
  CHECK(!i.has("Settings/base_directory"));
  CHECK(!i.has("gamePath"));
  CHECK(QDir(i.dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
  CHECK(boxes.texts.empty());

  // an empty base is the instance's own folder
  i.edit("baseDirEdit")->clear();
  CHECK(!tab.baseChanged() && tab.validate());
}

void pathsRefused(kit::DialogCloser& boxes)
{
  Instance_ i;
  PathsSettingsTab tab(*i.settings, *i.dialog);
  const auto refused = [&](const char* name, const QString& value, const char* says) {
    const QString before = i.edit(name)->text();
    i.edit(name)->setText(value);
    boxes.texts.clear();
    const bool ok = tab.validate();
    i.edit(name)->setText(before);
    return !ok && boxes.texts.size() == 1 && boxes.texts[0].contains(says);
  };
  CHECK(refused("baseDirEdit", "relative\\base", "isn't a full path"));
  CHECK(refused("modDirEdit", "mods", "isn't a full path"));
  CHECK(refused("downloadDirEdit", "C:downloads", "isn't a full path"));
  // one inside another, or the same one, in whatever case
  CHECK(refused("overwriteDirEdit", "%BASE_DIR%/mods/overwrite",
                "can't be the same or one inside the other"));
  CHECK(refused("downloadDirEdit", native(i.dir + "/MODS"),
                "can't be the same or one inside the other"));
  CHECK(refused("modDirEdit", native(i.dir), "can't be the same") ||
        !boxes.texts.empty());
  // a whole drive holds everything on it
  CHECK(refused("modDirEdit", i.dir.left(3), "can't be the same"));
  // a full path elsewhere and a network one are fine
  i.edit("modDirEdit")->setText(native(g_root + "/elsewhere/mods"));
  CHECK(tab.validate());
  i.edit("modDirEdit")->setText("\\\\server\\share\\mods");
  CHECK(tab.validate());
  // checking writes nothing
  CHECK(!i.has("Settings/mod_directory"));
  CHECK(!QFileInfo::exists(g_root + "/elsewhere"));

  // a layout that was already nested or relative doesn't block other changes
  Instance_ old("mod_directory=C:/o/mods\noverwrite_directory=C:/o/mods/overwrite\n"
                "download_directory=relative");
  PathsSettingsTab kept(*old.settings, *old.dialog);
  boxes.texts.clear();
  CHECK(kept.validate());
  old.edit("cacheDirEdit")->setText(native(g_root + "/cache2"));
  CHECK(kept.validate());
  CHECK(boxes.texts.empty());
}

void pathsSaved(kit::DialogCloser& boxes)
{
  Instance_ i;
  PathsSettingsTab tab(*i.settings, *i.dialog);
  const QString mods = g_root + "/moved/mods";
  QDir(g_root + "/moved").removeRecursively();
  i.edit("modDirEdit")->setText("  " + native(mods) + "  ");
  i.edit("downloadDirEdit")->setText("%BASE_DIR%\\got");
  CHECK(tab.validate());
  tab.update();
  CHECK(i.stored(FolderKeys[1]).toString() == mods);
  CHECK(i.stored(FolderKeys[0]).toString() == "%BASE_DIR%/got");
  CHECK(QFileInfo(mods).isDir() && QFileInfo(i.dir + "/got").isDir());
  // the others stay as they were, and aren't made
  CHECK(!i.has(FolderKeys[2]) && !i.has(FolderKeys[3]) && !i.has(FolderKeys[4]));
  CHECK(!QFileInfo::exists(i.dir + "/profiles"));

  // typed back to the default: the key goes away, the folder moved from stays
  kit::write(mods + "/keep.txt", "keep");
  i.edit("modDirEdit")->setText(native(i.dir + "/mods"));
  tab.update();
  CHECK(!i.has(FolderKeys[1]));
  CHECK(kit::read(mods + "/keep.txt") == "keep");
  CHECK(boxes.texts.empty());

  // a folder that can't be made: said, that path unchanged, the others saved
  kit::write(g_root + "/afile", "a file");
  i.edit("cacheDirEdit")->setText(native(g_root + "/afile/cache"));
  i.edit("overwriteDirEdit")->setText(native(g_root + "/moved/over"));
  tab.update();
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("couldn't be created"));
  CHECK(!i.has(FolderKeys[2]));
  CHECK(i.stored(FolderKeys[4]).toString() == g_root + "/moved/over");
  CHECK(kit::read(g_root + "/afile") == "a file");

  // stored folders that aren't there (a drive that isn't connected, a folder deleted
  // meanwhile) are left alone: OK on another page must not forget them
  Instance_ off("download_directory=Q:/not/there/downloads\nmod_directory=Q:/not/there\n"
                "cache_directory=%BASE_DIR%/deleted\nprofiles_directory=Q:/p\n"
                "overwrite_directory=Q:/o");
  PathsSettingsTab unplugged(*off.settings, *off.dialog);
  boxes.texts.clear();
  CHECK(unplugged.validate());
  unplugged.update();
  CHECK(off.stored(FolderKeys[0]).toString() == "Q:/not/there/downloads");
  CHECK(off.stored(FolderKeys[1]).toString() == "Q:/not/there");
  CHECK(off.stored(FolderKeys[2]).toString() == "%BASE_DIR%/deleted");
  CHECK(off.stored(FolderKeys[3]).toString() == "Q:/p");
  CHECK(off.stored(FolderKeys[4]).toString() == "Q:/o");
  CHECK(!QFileInfo::exists(off.dir + "/deleted"));
  CHECK(boxes.texts.empty());
}

void pathsBase(kit::DialogCloser& boxes)
{
  Instance_ i("cache_directory=C:/stays/cache");
  PathsSettingsTab tab(*i.settings, *i.dialog);
  const QString base = g_root + "/newbase";
  QDir(base).removeRecursively();
  i.edit("baseDirEdit")->setText(native(base));
  CHECK(tab.baseChanged());
  QStringList moved;
  CHECK(tab.validate(&moved));
  CHECK(moved.size() == 4 && moved.contains(base + "/mods") &&
        !moved.contains("C:/stays/cache"));
  tab.update();
  CHECK(i.stored("Settings/base_directory").toString() == base);
  // the folders under the base follow it and are made there; the explicit one stays
  CHECK(QFileInfo(base + "/mods").isDir() && QFileInfo(base + "/profiles").isDir());
  CHECK(i.stored(FolderKeys[2]).toString() == "C:/stays/cache");
  CHECK(QDir::fromNativeSeparators(i.settings->paths().mods()) == base + "/mods");

  // back to the instance's folder, Settings opened again: the key goes away
  SettingsDialog reopened(nullptr, *i.settings);
  PathsSettingsTab again(*i.settings, reopened);
  const auto edit = [&](const char* name) { return reopened.findChild<QLineEdit*>(name); };
  edit("baseDirEdit")->setText(native(i.dir));
  again.update();
  CHECK(!i.has("Settings/base_directory"));
  CHECK(QFileInfo(base + "/mods").isDir());
  CHECK(boxes.texts.empty());
}

void pathsBrowse(kit::DialogCloser& boxes)
{
  Instance_ i;
  PathsSettingsTab tab(*i.settings, *i.dialog);
  struct Button
  {
    const char* button;
    const char* edit;
  };
  const Button buttons[] = {{"browseBaseDirBtn", "baseDirEdit"},
                            {"browseDownloadDirBtn", "downloadDirEdit"},
                            {"browseModDirBtn", "modDirEdit"},
                            {"browseCacheDirBtn", "cacheDirEdit"},
                            {"browseProfilesDirBtn", "profilesDirEdit"},
                            {"browseOverwriteDirBtn", "overwriteDirEdit"}};
  for (const Button& b : buttons) {
    const QString before = i.edit(b.edit)->text();
    g_picked.clear();
    g_pickedFrom.clear();
    i.click(b.button);
    CHECK(i.edit(b.edit)->text() == before);  // cancelled
    // the picker starts at the folder, %BASE_DIR% expanded
    CHECK(g_pickedFrom.size() == 1 && !g_pickedFrom.value(0).contains("%BASE_DIR%"));
    g_picked = g_root + "/picked/" + b.edit;
    i.click(b.button);
    CHECK(i.edit(b.edit)->text() == native(g_picked));
    i.edit(b.edit)->setText(before);
  }

  // An empty base points to this instance. An empty field points to its
  // default subfolder, just as when clicking OK.
  i.edit("baseDirEdit")->clear();
  i.edit("modDirEdit")->clear();
  g_picked.clear();
  g_pickedFrom.clear();
  i.click("browseModDirBtn");
  CHECK(g_pickedFrom.value(0) == i.dir + "/mods");
  i.click("browseProfilesDirBtn");
  CHECK(g_pickedFrom.value(1) == i.dir + "/profiles");

  // finishing a field drops trailing separators and shows it as Windows does
  const char* edits[] = {"baseDirEdit",     "downloadDirEdit",  "modDirEdit",
                         "cacheDirEdit",    "profilesDirEdit",  "overwriteDirEdit"};
  for (const char* name : edits) {
    i.edit(name)->setText("  C:/some/folder//\\ ");
    emit i.edit(name)->editingFinished();
    CHECK(i.edit(name)->text() == "C:\\some\\folder");
  }
  CHECK(boxes.texts.empty());
}

void pathsGame(kit::DialogCloser& boxes)
{
  Instance_ i;
  PathsSettingsTab tab(*i.settings, *i.dialog);
  const QString shownGame = i.edit("managedGameDirEdit")->text();

  g_picked.clear();
  i.click("browseGameDirBtn");
  CHECK(i.edit("managedGameDirEdit")->text() == shownGame);
  CHECK(g_filter == "game.exe");

  // a file that isn't where the game keeps its program
  kit::write(g_root + "/wrong/game.exe", "MZ");
  g_picked = g_root + "/wrong/game.exe";
  boxes.texts.clear();
  i.click("browseGameDirBtn");
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("\"bin/x64\""));
  CHECK(i.edit("managedGameDirEdit")->text() == shownGame);
  tab.update();
  CHECK(!i.has("gamePath"));

  // another install: its folder is found from the program, and saved on OK only
  kit::write(g_root + "/other game/bin/x64/game.exe", "MZ");
  g_picked = g_root + "/other game/bin/x64/game.exe";
  i.click("browseGameDirBtn");
  CHECK(i.edit("managedGameDirEdit")->text() == native(g_picked));
  CHECK(!i.has("gamePath"));
  tab.update();
  CHECK(QString::fromUtf8(i.stored("gamePath").toByteArray()) ==
        native(g_root + "/other game"));
}

// ---- Workarounds

// answers the list windows (a QInputDialog each): the next text, or Cancel
class Lines : public QObject
{
public:
  std::deque<std::optional<QString>> answers;
  QStringList shown;
  QStringList titles;

  Lines()
  {
    m_timer.setInterval(30);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* d = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
      if (!d) {
        return;
      }
      shown << d->textValue();
      titles << d->windowTitle();
      std::optional<QString> next;
      if (!answers.empty()) {
        next = answers.front();
        answers.pop_front();
      }
      if (next) {
        d->setTextValue(*next);
        d->accept();
      } else {
        d->reject();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

const char* const Boxes[] = {"forceEnableBox", "lockGUIBox", "enableArchiveParsingBox",
                             "offlineBox", "proxyBox", "useCustomBrowser"};
const char* const BoxKeys[] = {
    "Settings/force_enable_core_files", "Settings/lock_gui",
    "Settings/archive_parsing_experimental", "Settings/offline_mode",
    "Settings/use_proxy", "Settings/use_custom_browser"};

void workaroundsOptions()
{
  g_credentials.clear();
  Instance_ i("force_enable_core_files=false\nlock_gui=false\noffline_mode=true\n"
              "app_id=1000\nuse_custom_browser=false");
  {
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    CHECK(!i.box("forceEnableBox")->isChecked() && !i.box("lockGUIBox")->isChecked());
    CHECK(i.box("offlineBox")->isChecked());
    CHECK(i.edit("appIDEdit")->text() == "1000");
    CHECK(!i.dialog->findChild<QGroupBox*>("steamSettingsGroup")->isHidden());
    CHECK(!i.edit("browserCommand")->isEnabled());

    // changed boxes reach the settings on OK only
    const bool before[] = {i.settings->game().forceEnableCoreFiles(),
                           i.settings->interface().lockGUI(),
                           i.settings->archiveParsing(),
                           i.settings->network().offlineMode(),
                           i.settings->network().useProxy(),
                           i.settings->network().useCustomBrowser()};
    for (const char* name : Boxes) {
      i.box(name)->toggle();
    }
    CHECK(i.settings->game().forceEnableCoreFiles() == before[0]);
    CHECK(i.settings->network().offlineMode() == before[3]);
    CHECK(i.edit("browserCommand")->isEnabled());
    i.edit("appIDEdit")->setText("1001");
    tab.update();
    CHECK(i.settings->game().forceEnableCoreFiles() == !before[0]);
    CHECK(i.settings->interface().lockGUI() == !before[1]);
    CHECK(i.settings->archiveParsing() == !before[2]);
    CHECK(i.settings->network().offlineMode() == !before[3]);
    CHECK(i.settings->network().useProxy() == !before[4]);
    CHECK(i.settings->network().useCustomBrowser() == !before[5]);
    CHECK(i.stored("Settings/app_id").toString() == "1001");

    // the game's own ID isn't written down
    i.edit("appIDEdit")->setText("489830");
    tab.update();
    CHECK(!i.has("Settings/app_id"));
  }

  // these games don't start through Steam: the card isn't shown
  for (const char* game : {"eldenring", "nightreign"}) {
    Instance_ er({}, game);
    WorkaroundsSettingsTab tab(*er.settings, *er.dialog);
    CHECK(er.dialog->findChild<QGroupBox*>("steamSettingsGroup")->isHidden());
  }
}

// the real deployment or the virtual file system: only for a game whose plugin supports it
void workaroundsDeployment()
{
  {
    // a plugin without the method
    Instance_ i;
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    CHECK(i.box("realDeploymentBox") == nullptr);
    tab.update();
    CHECK(!i.has("Settings/deployment"));
  }
  {
    // the Python bridge has the method for every game: no answer, no switch, and
    // what is written by hand stays
    DeployingGame other;
    other.answer = QVariant();
    Instance_ i("deployment=classic");
    i.settings->game().setPlugin(&other);
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    CHECK(i.box("realDeploymentBox") == nullptr);
    tab.update();
    CHECK(i.stored("Settings/deployment").toString() == "classic");
  }
  DeployingGame game;
  {
    Instance_ i;
    i.settings->game().setPlugin(&game);
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    auto* box = i.box("realDeploymentBox");
    CHECK(box != nullptr && box->isChecked() && !box->toolTip().isEmpty());
    // only asked whether it can, never for a profile's files
    CHECK(!game.asked.isEmpty() && game.asked.join(QString()).isEmpty());
    // OK without a change writes nothing
    tab.update();
    CHECK(!i.has("Settings/deployment"));
    // off: the virtual file system, on OK only
    box->setChecked(false);
    CHECK(i.settings->game().realDeployment());
    tab.update();
    CHECK(!i.settings->game().realDeployment());
    CHECK(i.stored("Settings/deployment").toString() == "classic");
    // and on again
    box->setChecked(true);
    tab.update();
    CHECK(i.settings->game().realDeployment());
    CHECK(i.stored("Settings/deployment").toString() == "real");
  }
  {
    // "classic" written by hand for beta 21 shows as off, and OK keeps it
    Instance_ i("deployment=classic");
    i.settings->game().setPlugin(&game);
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    CHECK(!i.box("realDeploymentBox")->isChecked());
    tab.update();
    CHECK(i.stored("Settings/deployment").toString() == "classic");
  }
  {
    // off by default (Cyberpunk 2077): shown off and said so, nothing written
    // until it is turned on
    DeployingGame fresh;
    fresh.answer = QVariantMap{{"executables", QStringList{"game.exe"}}, {"default", false}};
    Instance_ i;
    i.settings->game().setPlugin(&fresh);
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    auto* box = i.box("realDeploymentBox");
    CHECK(box != nullptr && !box->isChecked() && box->toolTip().contains("new for this game"));
    tab.update();
    CHECK(!i.has("Settings/deployment"));
    box->setChecked(true);
    tab.update();
    CHECK(i.settings->game().realDeployment(false));
    CHECK(i.stored("Settings/deployment").toString() == "real");
  }
}

void workaroundsSteamLogin()
{
  const std::wstring password = L"ModOrganizer2_steam_password";

  // another instance saved a password; this one has no user: it isn't shown here and
  // pressing OK keeps it
  g_credentials = {{password, L"other-instance"}};
  Instance_ none;
  {
    WorkaroundsSettingsTab tab(*none.settings, *none.dialog);
    CHECK(none.edit("steamUserEdit")->text().isEmpty());
    CHECK(none.edit("steamPassEdit")->text().isEmpty());
    g_credentialWrites = 0;
    tab.update();
    CHECK(g_credentialWrites == 0);
    CHECK(g_credentials[password] == L"other-instance");
    CHECK(!none.has("Settings/steam_username"));

    // without a user the password field is off, and what it holds is neither saved
    // nor deletes the shared password
    CHECK(!none.edit("steamPassEdit")->isEnabled());
    none.edit("steamPassEdit")->setText("typed");
    tab.update();
    CHECK(g_credentialWrites == 0);
    CHECK(g_credentials[password] == L"other-instance");
    CHECK(!none.has("Settings/steam_username"));
    // a user turns the field on; erased again before OK, nothing changes
    none.edit("steamUserEdit")->setText("someone");
    CHECK(none.edit("steamPassEdit")->isEnabled());
    none.edit("steamUserEdit")->clear();
    CHECK(!none.edit("steamPassEdit")->isEnabled());
    tab.update();
    CHECK(g_credentialWrites == 0);
    CHECK(g_credentials[password] == L"other-instance");

    // a user typed with the password field left empty: the user is saved and the
    // shared password stays (it was deleted)
    none.edit("steamPassEdit")->clear();
    none.edit("steamUserEdit")->setText("newcomer");
    tab.update();
    CHECK(none.stored("Settings/steam_username").toString() == "newcomer");
    CHECK(g_credentials.count(password) == 1);
    CHECK(g_credentials[password] == L"other-instance");
  }

  Instance_ i("steam_username=player");
  {
    WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
    CHECK(i.edit("steamUserEdit")->text() == "player");
    CHECK(i.edit("steamPassEdit")->text() == "other-instance");
    CHECK(i.edit("steamPassEdit")->isEnabled());
    g_credentialWrites = 0;
    tab.update();
    CHECK(g_credentialWrites == 0);

    i.edit("steamPassEdit")->setText("changed");
    tab.update();
    CHECK(g_credentials[password] == L"changed");
    CHECK(i.stored("Settings/steam_username").toString() == "player");

    i.edit("steamUserEdit")->setText("second");
    tab.update();
    CHECK(i.stored("Settings/steam_username").toString() == "second");

    // Windows refusing the write is logged
    g_credentialFails = true;
    kit::logLines().clear();
    i.edit("steamPassEdit")->setText("refused");
    tab.update();
    CHECK(kit::logHas("Storing or deleting password failed"));
    CHECK(g_credentials[password] == L"changed");
    g_credentialFails = false;

    // no user: the user and the password are removed
    i.edit("steamUserEdit")->clear();
    CHECK(!i.edit("steamPassEdit")->isEnabled());
    tab.update();
    CHECK(!i.has("Settings/steam_username"));
    CHECK(g_credentials.count(password) == 0);
  }
}

void workaroundsLists(kit::DialogCloser& boxes)
{
  g_credentials.clear();
  Instance_ i;
  i.settings->setExecutablesBlacklist("Chrome.exe;steam.exe");
  i.settings->setSkipFileSuffixes({".bak"});
  i.settings->setSkipDirectories({".git"});
  Lines lines;
  boxes.enabled = false;

  WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
  // cancelled: nothing changes, also after OK
  i.click("execBlacklistBtn");
  i.click("skipFileSuffixBtn");
  i.click("skipDirectoriesBtn");
  CHECK(lines.shown ==
        QStringList({"Chrome.exe\nsteam.exe", ".bak", ".git"}));
  tab.update();
  CHECK(i.settings->executablesBlacklist() == "Chrome.exe;steam.exe");
  CHECK(i.settings->skipFileSuffixes() == QStringList{".bak"});
  CHECK(i.settings->skipDirectories() == QStringList{".git"});

  // accepted: blank lines and lines that aren't programs go, kept until OK
  lines.answers = {QString("  a.EXE  \n\nnotes.txt\nb.exe"),
                   QString(" .tmp \n\n  .old"), QString("\n docs \n")};
  i.click("execBlacklistBtn");
  i.click("skipFileSuffixBtn");
  i.click("skipDirectoriesBtn");
  CHECK(i.settings->executablesBlacklist() == "Chrome.exe;steam.exe");
  CHECK(i.settings->skipDirectories() == QStringList{".git"});
  tab.update();
  CHECK(i.settings->executablesBlacklist() == "a.EXE;b.exe");
  CHECK(i.settings->skipFileSuffixes() == QStringList({".tmp", ".old"}));
  CHECK(i.settings->skipDirectories() == QStringList{"docs"});

  // emptied lists are saved empty
  lines.answers = {QString(), QString(), QString()};
  i.click("execBlacklistBtn");
  i.click("skipFileSuffixBtn");
  i.click("skipDirectoriesBtn");
  tab.update();
  CHECK(i.settings->executablesBlacklist().isEmpty());
  CHECK(i.settings->skipFileSuffixes().isEmpty());
  CHECK(i.settings->skipDirectories().isEmpty());

  // the same list from elsewhere (a program's right-click menu) saves at once
  i.settings->setExecutablesBlacklist("keep.exe");
  CHECK(!WorkaroundsSettingsTab::changeBlacklistNow(i.dialog.get(), *i.settings));
  CHECK(i.settings->executablesBlacklist() == "keep.exe");
  lines.answers = {QString("new.exe")};
  CHECK(WorkaroundsSettingsTab::changeBlacklistNow(i.dialog.get(), *i.settings));
  CHECK(i.settings->executablesBlacklist() == "new.exe");
  boxes.enabled = true;
}

void workaroundsButtons(kit::DialogCloser& boxes)
{
  g_credentials.clear();
  Instance_ i("use_custom_browser=true\ncustom_browser=old.exe");
  WorkaroundsSettingsTab tab(*i.settings, *i.dialog);
  CHECK(i.edit("browserCommand")->isEnabled());

  const QString before = i.edit("browserCommand")->text();
  g_picked.clear();
  i.click("browseCustomBrowser");
  CHECK(i.edit("browserCommand")->text() == before);
  CHECK(g_filter.contains("*.exe"));
  g_picked = "C:/Program Files/Browser/browser.exe";
  i.click("browseCustomBrowser");
  CHECK(i.edit("browserCommand")->text() ==
        "\"C:\\Program Files\\Browser\\browser.exe\" \"%1\"");
  tab.update();
  CHECK(i.settings->network().customBrowserCommand() ==
        i.edit("browserCommand")->text());

  // back-dating works on the game's data folder
  g_backdated.clear();
  i.click("bsaDateBtn");
  CHECK(g_backdated.size() == 2 &&
        QDir(g_backdated.value(1)) == QDir(g_root + "/game/Data"));

  // resetting the windows: Cancel does nothing; Restart accepts Settings and asks for it
  g_accepted = 0;
  boxes.answers.clear();
  boxes.texts.clear();
  QTimer cancel;
  QObject::connect(&cancel, &QTimer::timeout, [] {
    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      box->escapeButton()->click();
    }
  });
  boxes.enabled = false;
  cancel.start(30);
  i.click("resetGeometryBtn");
  cancel.stop();
  boxes.enabled = true;
  CHECK(g_accepted == 0 && i.dialog->exitNeeded() == Exit::None);
  CHECK(!i.dialog->restartConfirmed());
  i.click("resetGeometryBtn");  // the default button restarts
  CHECK(g_accepted == 1);
  CHECK(i.dialog->exitNeeded().testFlag(Exit::Restart));
  CHECK(i.dialog->restartConfirmed());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("settingstabs_test");
  g_root = kit::scratch("settingstabs");
  MOBase::TutorialManager::init(QString(), nullptr);  // the window is a tutorable one
  GlobalSettings::setApplicationDirectory(g_root + "/app");
  kit::write(g_root + "/app/portable.txt", "x");

  try {
    kit::DialogCloser boxes;
    std::printf("-- paths\n");
    pathsShownAndUnchanged(boxes);
    pathsRefused(boxes);
    pathsSaved(boxes);
    pathsBase(boxes);
    pathsBrowse(boxes);
    pathsGame(boxes);
    std::printf("-- workarounds\n");
    workaroundsOptions();
  workaroundsDeployment();
    workaroundsSteamLogin();
    workaroundsLists(boxes);
    workaroundsButtons(boxes);
  } catch (const std::exception& e) {
    std::printf("FAIL: %s\n", e.what());
    return 1;
  }

  QDir(g_root).removeRecursively();
  return kit::finish("settingstabs_test");
}

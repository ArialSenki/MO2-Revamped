// MO2 Revamped: tests for installing a Wabbajack list from its window (wabbajackdialog.cpp,
// not shipped): what the window shows of a list, checking the downloads, the install question
// and the folders it refuses, a real install (wabbajackinstaller.cpp) into a temp folder, the
// instance made for it with what the list's ModOrganizer.ini says (its copy of the game, its
// profile and programs), the categories, the theme, installing again after failures and
// stopping an install. The real window over real files and the real download queue; the core,
// the settings, the instances and the wizard are stand-ins (wabbajackui_fakes.h), the queue's
// network is a fake that gives nothing, the file pickers answer from the test and no web
// address is opened. wabbajackdialog.cpp is part of this source. Offscreen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajackinstall_test
#include "wabbajackdialog.h"

#include "downloadtest_net.h"
#include "shared/util.h"
#include "testkit.h"
#include "testlog.h"
#include "wabbajack_testkit.h"
#include "wabbajackdownloadhost.h"
#include "wabbajackinstance.h"

#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeWidget>

#include <deque>

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

namespace
{
bool g_restarts = true;
int g_restarted = 0;
std::vector<Wabbajack::InstanceInfo> g_infos;
QString g_pickFile, g_pickDir;

// the queue's network: nothing is sent anywhere
class QuietHost : public IWabbajackDownloadHost
{
public:
  QList<QUrl> urls;
  int asked   = 0;
  bool refuse = false;  // every request fails at once
  QNetworkReply* get(const QNetworkRequest& request) override
  {
    auto* reply = new dltest::ManualReply(request.url().toString());
    ++asked;
    if (refuse) {
      QTimer::singleShot(0, reply, [reply] {
        reply->head(404);
        reply->finish(QNetworkReply::ContentNotFoundError);
      });
    }
    return reply;
  }
  void connectApi(QObject*, ApiResult, ApiFailed) override {}
  Account account() const override { return Account::Free; }
  // Nexus never answers
  int requestApiPath(const QString&, const QVariant&, const QString&) override
  {
    return limit ? -1 : ++apiRequests;
  }
  bool limit = false;
  int apiRequests = 0;
  void openUrl(const QUrl& url) override { urls << url; }
  double timeScale() const override { return 0.01; }
};
QuietHost g_host;
}  // namespace

bool ExitModOrganizer(ExitFlags)
{
  ++g_restarted;
  return g_restarts;
}

// MO2 is asking whether to quit; quitting is certain
namespace
{
bool g_exiting  = false;
bool g_canClose = false;
}
bool ModOrganizerExiting()
{
  return g_exiting;
}
bool ModOrganizerCanCloseNow()
{
  return g_canClose;
}

void Wabbajack::writeInstanceInfo(const QString&, const InstanceInfo& info)
{
  g_infos.push_back(info);
}

namespace Wabbajack
{
// the queue's constructor for the running MO2, here over the quiet host
DownloadQueue::DownloadQueue(std::shared_ptr<const ModList> list, QString gameDirectory,
                             QObject* parent)
    : DownloadQueue(std::move(list), std::move(gameDirectory), &g_host, parent)
{}
}  // namespace Wabbajack

// run while a file or folder picker is up
std::function<void()> g_whilePicking;

struct TestFileDialog
{
  static QString getOpenFileName(QWidget*, const QString&, const QString& = {},
                                 const QString& = {})
  {
    return g_pickFile;
  }
  static QString getExistingDirectory(QWidget*, const QString&, const QString& = {})
  {
    const QString picked = g_pickDir;
    if (g_whilePicking) {
      std::exchange(g_whilePicking, nullptr)();
    }
    return picked;
  }
};

// Windows that can't tell the display's mode
bool g_noDisplayMode = false;
BOOL testEnumDisplaySettings(LPCWSTR device, DWORD mode, DEVMODEW* out)
{
  return g_noDisplayMode ? FALSE : EnumDisplaySettingsW(device, mode, out);
}

// as settings.h: the window calls Settings::interface()
#undef interface
#define QFileDialog TestFileDialog
#define EnumDisplaySettingsW testEnumDisplaySettings
#include "wabbajackdialog.cpp"
#undef EnumDisplaySettingsW
#undef QFileDialog

namespace
{
using Dialog = WabbajackDialog;

void pumpFor(int ms)
{
  dltest::pump(ms);
}

bool waitUntil(const std::function<bool()>& done, int ms = 20000)
{
  return dltest::waitFor(done, ms);
}

// answers the window's questions: the install question by the next step, a message box by
// the button whose text is `press` (else its escape button)
class Driver : public QObject
{
public:
  std::deque<std::function<void(QDialog&)>> steps;
  QStringList boxes;
  QString press;

  Driver()
  {
    m_timer.setInterval(15);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* w = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!w || m_busy) {
        return;
      }
      m_busy = true;
      if (auto* box = qobject_cast<QMessageBox*>(w)) {
        boxes << box->text() + "\n" + box->informativeText();
        QAbstractButton* target = nullptr;
        for (auto* b : box->buttons()) {
          if (!press.isEmpty() && b->text() == press) {
            target = b;
          }
        }
        if (target) {
          target->click();
        } else {
          box->reject();
        }
      } else if (!steps.empty()) {
        const auto step = steps.front();
        steps.pop_front();
        step(*w);
      } else {
        w->reject();
      }
      m_busy = false;
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
  bool m_busy = false;
};

// the install question's fields
struct Question
{
  QDialog& d;
  QLineEdit* name() const
  {
    for (auto* e : d.findChildren<QLineEdit*>()) {
      if (e->accessibleName() != "Install folder") {
        return e;
      }
    }
    return nullptr;
  }
  QLineEdit* folder() const
  {
    for (auto* e : d.findChildren<QLineEdit*>()) {
      if (e->accessibleName() == "Install folder") {
        return e;
      }
    }
    return nullptr;
  }
  QString note() const
  {
    QString all;
    for (auto* l : d.findChildren<QLabel*>("instanceDetailCaption")) {
      if (l->accessibleName().isEmpty()) {
        all += l->text();
      }
    }
    return all;
  }
  QPushButton* ok() const
  {
    return d.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
  }
  // the checks run once typing pauses
  void set(const QString& n, const QString& f) const
  {
    name()->setText(n);
    folder()->setText(QDir::toNativeSeparators(f));
    emit folder()->textEdited(folder()->text());
    pumpFor(250);
  }
};

struct Game : dltest::FakeGame
{
  QString dir;
  bool installed = true;
  QStringList variants{"Regular", "GOG"};
  Game()
      : dltest::FakeGame("SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition")
  {}
  QString gameName() const override { return "Skyrim Special Edition"; }
  bool isInstalled() const override { return installed; }
  QDir gameDirectory() const override { return QDir(dir); }
  QDir dataDirectory() const override { return QDir(dir + "/Content"); }
  QStringList gameVariants() const override { return variants; }
  QString binaryName() const override { return "SkyrimSE.exe"; }
  bool looksValid(QDir const& d) const override { return d.exists("SkyrimSE.exe"); }
  QString gameVersion() const override { return "1.6.1170.0"; }
};

struct Rig
{
  QString root, downloads, game, instances, install, listPath;
  OrganizerCore core;
  Game skyrim;
  DownloadManager manager;
  wjkit::Spec spec;
  QPointer<Dialog> w;

  explicit Rig(const QString& name)
  {
    root      = kit::scratch("wj-" + name);
    downloads = root + "/downloads";
    game      = root + "/Skyrim GOG";
    instances = root + "/instances";
    install   = root + "/Test List";
    listPath  = root + "/list.wabbajack";
    for (const QString& d : {downloads, game + "/Content", instances,
                             root + "/watched", root + "/current"}) {
      QDir().mkpath(d);
    }
    skyrim.dir               = game;
    core.managed             = &skyrim;
    core.m_plugins.games     = {&skyrim};
    core.m_settings.file     = root + "/current/ModOrganizer.ini";
    manager.directory        = downloads;
    core.downloads           = &manager;
    Settings::current()      = &core.m_settings;
    GlobalSettings::values().clear();
    // never the user's own Downloads folder
    GlobalSettings::setValue("Wabbajack/watchFolder", root + "/watched");
    auto& manager_ = InstanceManager::singleton();
    manager_.root  = instances;
    manager_.global.clear();
    manager_.portable.clear();
    manager_.switched.clear();
    CreateInstanceDialog::made().clear();
    CreateInstanceDialog::fails() = false;
    g_infos.clear();
    g_restarted = 0;
    g_restarts  = true;
    g_pickFile.clear();
    g_pickDir.clear();
    g_host.urls.clear();
    g_host.refuse = false;
    kit::logLines().clear();
  }

  ~Rig()
  {
    if (w) {
      w->stopInstallAndWait();
      delete w.data();
    }
    pumpFor(20);
    Settings::current() = nullptr;
  }

  // an archive of the list, in the downloads folder
  QByteArray archive(const QString& file, const std::vector<wjkit::ZipFile>& inside,
                     bool present = true)
  {
    const QByteArray zip = wjkit::zipOf(inside);
    spec.archives.append(wjkit::archiveOf(
        zip, file,
        wjkit::withType("HttpDownloader, Wabbajack.Lib",
                        {{"Url", "https://files.test/" + file}})));
    if (present) {
      wjkit::write(downloads + "/" + file, zip);
    }
    return zip;
  }

  void text(const QString& id, const QString& to, const QByteArray& content,
            bool remap = false)
  {
    spec.blob(id, content);
    spec.directives.append(wjkit::inlineFile(
        id, to, content,
        remap ? "RemappedInlineFile, Wabbajack.Lib" : "InlineFile, Wabbajack.Lib"));
  }

  // a small list: a mod from one archive, two profiles
  void usualList(bool present = true)
  {
    const QByteArray plugin = "a plugin";
    const QByteArray zip = archive("mod.zip", {{"a.esp", plugin}}, present);
    spec.directives.append(
        wjkit::fromArchive(zip, {"a.esp"}, "mods\\ModA\\a.esp", plugin));
    text("p1", "profiles\\Main\\modlist.txt", "+ModA\r\n");
    text("p2", "profiles\\Second\\modlist.txt", "+ModA\r\n");
  }

  void open()
  {
    spec.write(listPath);
    w = new Dialog(core, listPath);
    w->show();
    CHECK(waitUntil([this] {
      return !label("wabbajackNeedsCard").isNull() &&
             w->findChild<QFrame*>("wabbajackNeedsCard")->isVisibleTo(w);
    }));
  }
  QPointer<QWidget> label(const char* name) const
  {
    return w->findChild<QWidget*>(name);
  }
  QPushButton* button(const char* name) const
  {
    return w->findChild<QPushButton*>(name);
  }
  QString allText() const
  {
    QString all;
    for (auto* l : w->findChildren<QLabel*>()) {
      if (l->isVisibleTo(w)) {
        all += l->text() + "\n";
      }
    }
    return all;
  }
  bool says(const QString& text) const { return allText().contains(text); }
  QString status() const
  {
    QString all;
    for (auto* l : w->findChildren<QLabel*>("instanceDetailCaption")) {
      if (l->parentWidget() == w) {
        all += l->text();
      }
    }
    return all;
  }
  // Check by hash, until Install is offered
  void check()
  {
    button("wabbajackCheck")->click();
    CHECK(waitUntil([this] {
      return button("wabbajackInstall")->isEnabled();
    }));
  }
  // opens the install question, installs under that name into that folder, and
  // waits for the end
  void installAs(Driver& driver, const QString& name, const QString& folder)
  {
    driver.steps.push_back([=](QDialog& d) {
      Question q{d};
      q.set(name, folder);
      CHECK(q.ok()->isEnabled());
      q.ok()->click();
    });
    button("wabbajackInstall")->click();
    CHECK(waitUntil([this] {
      return !w || !w->isInstalling();
    }));
    pumpFor(100);
  }
  QByteArray file(const QString& relative) const
  {
    return kit::read(install + "/" + relative);
  }
  QString ini() const { return instances + "/Mine/ModOrganizer.ini"; }
};

// ---- what the window shows

void testShows()
{
  Rig r("shows");
  r.usualList();
  r.spec.top["Name"]        = "Test List";
  r.spec.top["Description"] = "First\\nSecond <b>line</b>";
  r.spec.top["IsNSFW"]      = true;
  r.spec.top["Website"]     = "https://example.test/site";
  r.spec.top["Readme"]      = "file:///C:/Windows/win.ini";
  r.archive("unused.zip", {{"x", "x"}}, false);
  r.open();
  CHECK(r.w->windowTitle() == "Wabbajack list: Test List");
  CHECK(r.w->path() == r.listPath);
  CHECK(r.says("by Tester · version 1.2.3 · Skyrim Special Edition · adult content"));
  CHECK(r.says("First\nSecond <b>line</b>"));  // text, never markup
  CHECK(r.says("made for") || r.says("made with Wabbajack 4.0"));
  CHECK(r.says("2 files copied from archives") || r.says("files copied from archives"));
  CHECK(r.says("found in"));
  CHECK(r.says("2 archives"));
  auto* tree = r.w->findChild<QTreeWidget*>();
  CHECK(tree->topLevelItemCount() == 2);
  CHECK(tree->topLevelItem(0)->text(1) == "Direct download");
  // web links only
  QPushButton* site = nullptr;
  bool readme       = false;
  for (auto* b : r.w->findChildren<QPushButton*>()) {
    if (b->text() == "Website") {
      site = b;
    }
    readme = readme || b->text() == "Readme";
  }
  CHECK(site != nullptr && !readme);
  site->click();
  CHECK(kit::logHas("mo2r-test-no-browser"));
  // not checked yet: no install
  CHECK(!r.button("wabbajackInstall")->isEnabled());
  CHECK(r.button("wabbajackInstall")->toolTip().contains("downloaded and verified"));
  CHECK(!r.w->isRunning() && !r.w->isInstalling() && !r.w->hasModalOpen());
  CHECK(!r.w->claimNxm("nxm://skyrimspecialedition/mods/1/files/1"));
  r.w->stopInstallAndWait();  // nothing runs
  r.check();
  CHECK(r.button("wabbajackInstall")->toolTip().startsWith("Installs the list"));

  // another downloads folder is kept for the instance; nothing there to install
  QDir().mkpath(r.root + "/empty");
  g_pickDir = r.root + "/empty";
  for (auto* b : r.w->findChildren<QPushButton*>()) {
    if (b->text() == "Choose…") {
      b->click();
    }
  }
  pumpFor(300);
  CHECK(r.core.m_settings.kept.value("Settings/wabbajack_downloads_folder").toString() ==
        r.root + "/empty");
  CHECK(!r.button("wabbajackInstall")->isEnabled());
  // closing: nothing was installed, nothing remembered to resume
  r.button("wabbajackClose")->click();
  CHECK(waitUntil([&] {
    return r.w.isNull();
  }));
  CHECK(!QFileInfo::exists(r.install));
}

// without the game, or its plugin: said, and no install
void testNoGame()
{
  {
    Rig r("notinstalled");
    r.usualList();
    r.skyrim.installed = false;
    r.open();
    CHECK(r.says("isn't installed on this PC"));
    CHECK(!r.button("wabbajackInstall")->isEnabled());
    CHECK(r.button("wabbajackInstall")->toolTip().contains("game isn't installed"));
  }
  {
    Rig r("noplugin");
    r.usualList();
    r.core.m_plugins.games.clear();
    r.open();
    CHECK(r.says("no game plugin for Skyrim Special Edition"));
    CHECK(r.button("wabbajackInstall")->toolTip().contains("no game plugin"));
  }
}

// ---- the install question

void testQuestion()
{
  Rig r("question");
  r.usualList();
  r.open();
  r.check();
  Driver driver;
  // what is in the way of each choice; nothing is made by asking
  QDir().mkpath(r.instances + "/Taken");
  InstanceManager::singleton().global = {r.root + "/elsewhere/Portable"};
  kit::write(r.root + "/full/file.txt", "the user's");
  driver.steps.push_back([&](QDialog& d) {
    Question q{d};
    // the name and the folder it starts with: beside the downloads
    CHECK(q.name()->text() == "Test List");
    CHECK(QDir::fromNativeSeparators(q.folder()->text()) == r.install);
    CHECK(q.ok()->isEnabled() && q.note().contains("will be written there"));
    // the folder follows the name until it is typed
    q.name()->setText("Other");
    CHECK(!q.ok()->isEnabled());
    pumpFor(250);
    CHECK(QDir::fromNativeSeparators(q.folder()->text()) == r.root + "/Other");

    const auto refused = [&](const QString& name, const QString& folder,
                             const QString& why) {
      q.set(name, folder);
      const bool ok = !q.ok()->isEnabled() && q.note().contains(why);
      if (!ok) {
        std::printf("note for %s: %s\n", qUtf8Printable(why), qUtf8Printable(q.note()));
      }
      return ok;
    };
    const QString good = r.root + "/new";
    CHECK(refused("", good, "Enter a name"));
    CHECK(refused("a<b", good, "Windows doesn't allow this name"));
    CHECK(refused("Taken", good, "already exists"));
    CHECK(refused("portable", good, "already exists"));
    CHECK(refused("Mine", "relative/folder", "Choose the folder"));
    CHECK(refused("Mine", "", "Choose the folder"));
    CHECK(refused("Mine", "C:/", "drive's root"));
    CHECK(refused("Mine", r.game, "game's folder"));
    CHECK(refused("Mine", r.game + "/Content/x", "game's folder"));
    CHECK(refused("Mine", r.root, "game's folder"));  // around it
    CHECK(refused("Mine", r.downloads, "downloads folder"));
    CHECK(refused("Mine", r.downloads + "/sub", "downloads folder"));
    CHECK(refused("Mine", r.root + "/full", "isn't empty"));
    CHECK(refused("Mine", r.root + "/" + QString(260, 'x'), "longer than Windows allows"));
    // the picker fills it in
    g_pickDir = r.root + "/picked";
    for (auto* b : d.findChildren<QPushButton*>()) {
      if (b->text() == "Choose…") {
        b->click();
      }
    }
    pumpFor(250);
    CHECK(QDir::fromNativeSeparators(q.folder()->text()) == r.root + "/picked");
    CHECK(q.ok()->isEnabled());
    d.reject();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
  CHECK(driver.steps.empty());
  CHECK(!r.w->isInstalling() && CreateInstanceDialog::made().empty());
  CHECK(!QFileInfo::exists(r.install) && !QFileInfo::exists(r.root + "/picked"));
  CHECK(kit::read(r.root + "/full/file.txt") == "the user's");

  // a folder that can't be made after all
  kit::write(r.root + "/blocker", "a file");
  driver.steps.push_back([&](QDialog& d) {
    Question q{d};
    q.set("Mine", r.root + "/blocker/inside");
    CHECK(q.ok()->isEnabled());
    q.ok()->click();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
  CHECK(driver.boxes.size() == 1 && driver.boxes.value(0).contains("can't be made"));
  CHECK(!r.w->isInstalling());
}

// the folder first proposed: never inside MO2's instances, nor too deep for the list
void testProposedFolder()
{
  {
    Rig r("proposed");
    const QString drive = r.root.left(3);
    CHECK(proposedInstallFolder(r.downloads, "A", 100) == r.root + "/A");
    CHECK(proposedInstallFolder(r.downloads, "A", 0) == r.root + "/A");
    // the downloads of an instance, standard or elsewhere with its own ini
    CHECK(proposedInstallFolder(r.instances + "/Open/downloads", "A", 100) ==
          drive + "Lists/A");
    kit::write(r.root + "/portable/ModOrganizer.ini", "[General]");
    CHECK(proposedInstallFolder(r.root + "/portable/downloads", "A", 100) ==
          drive + "Lists/A");
    // to the last character beside the downloads, and one more
    const int fits = 259 - 1 - int((r.root + "/A").size());
    CHECK(proposedInstallFolder(r.downloads, "A", fits) == r.root + "/A");
    CHECK(proposedInstallFolder(r.downloads, "A", fits + 1) == drive + "Lists/A");
    // the downloads' own drive, whichever way its separators are written
    for (const QString& dl : {QString("Q:/Dl/downloads"), QString("Q:\\Dl\\downloads")}) {
      CHECK(proposedInstallFolder(dl, "A", 300) == "Q:/Lists/A");
    }
  }
  {
    // inside another instance, nothing installs: its ini above the folder, or
    // the folder it keeps its files in
    Rig r("inside-instance");
    kit::write(r.root + "/portable/ModOrganizer.ini", "[General]");
    kit::write(r.root + "/standard/ModOrganizer.ini",
               "[Settings]\nbase_directory=" + (r.root + "/base").toUtf8() + "\n");
    InstanceManager::singleton().global = {r.root + "/standard"};
    CHECK(instanceAround(r.root + "/portable/test") == r.root + "/portable");
    CHECK(instanceAround(r.root + "/portable/a/b") == r.root + "/portable");
    CHECK(instanceAround(r.root + "/BASE/test").compare(r.root + "/base",
                                                         Qt::CaseInsensitive) == 0);
    CHECK(instanceAround(r.root + "/portable").isEmpty());
    CHECK(instanceAround(r.root + "/base").isEmpty());
    CHECK(instanceAround(r.root + "/free/test").isEmpty());
    r.usualList();
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      for (const QString& inside : {r.root + "/portable/test", r.root + "/base/test"}) {
        q.set("Mine", inside);
        CHECK(!q.ok()->isEnabled() && q.note().contains("inside another instance"));
      }
      // an install begun there before goes on
      QDir().mkpath(installStateFolder(r.root + "/portable/test"));
      q.set("Mine", r.root + "/portable/test");
      CHECK(!q.note().contains("inside another instance"));
      q.set("Mine", r.root + "/free/test");
      CHECK(q.ok()->isEnabled());
      d.reject();
    });
    r.button("wabbajackInstall")->click();
    pumpFor(100);
    CHECK(driver.steps.empty());
  }
  // the window proposes it, and follows the name
  Rig r("proposed-window");
  r.manager.directory = r.instances + "/Open/downloads";
  QDir().mkpath(r.manager.directory);
  r.downloads = r.manager.directory;
  r.usualList();
  r.open();
  r.check();
  Driver driver;
  driver.steps.push_back([&](QDialog& d) {
    Question q{d};
    const QString lists = r.root.left(3) + "Lists/";
    CHECK(QDir::fromNativeSeparators(q.folder()->text()) == lists + "Test List");
    q.name()->setText("Other");
    CHECK(QDir::fromNativeSeparators(q.folder()->text()) == lists + "Other");
    d.reject();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
  CHECK(driver.steps.empty());
}

// the programs the list would put in the game's folder are named
void testGamePrograms()
{
  Rig r("programs");
  r.usualList();
  for (int i = 0; i < 8; ++i) {
    r.text(QString("dll%1").arg(i),
           QString("Game Folder Files\\tool%1.dll").arg(i), "MZ");
  }
  r.open();
  r.check();
  Driver driver;
  driver.steps.push_back([&](QDialog& d) {
    QString text;
    for (auto* l : d.findChildren<QLabel*>()) {
      if (l->accessibleName() == "Programs and DLLs for the game's folder") {
        text = l->text();
      }
    }
    CHECK(text.contains("tool0.dll") && text.contains("and 2 more"));
    // it says what copies them: the option above
    CHECK(text.startsWith("Programs and DLLs this option copies into the game's folder ("));
    auto* all  = d.findChild<QPushButton*>("wabbajackGameProgramsShowAll");
    auto* list = d.findChild<QPlainTextEdit*>("wabbajackGameProgramsList");
    CHECK(all && list && !list->isVisibleTo(&d));
    all->click();
    CHECK(list->isVisibleTo(&d) && list->toPlainText().contains("tool7.dll"));
    CHECK(all->text() == "Hide the list");
    all->click();
    CHECK(!list->isVisibleTo(&d));
    d.reject();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
  CHECK(driver.steps.empty());
}

// ---- the install and its instance

QByteArray listIni()
{
  const char* mo2  = "{--||MO2_PATH_MAGIC_FORWARD||--}";
  const char* game = "{--||GAME_PATH_MAGIC_FORWARD||--}";
  QString ini      = QString(
                    "[General]\r\n"
                    "gamePath=@ByteArray(%1/Stock Game)\r\n"
                    "selected_profile=@ByteArray(Second)\r\n"
                    "[customExecutables]\r\n"
                    "1\\title=Explore Virtual Folder\r\n"
                    "1\\binary=%1/explorer++/Explorer++.exe\r\n"
                    "2\\title=Author tool\r\n"
                    "2\\binary=Z:/Modding/xEdit.exe\r\n"
                    "3\\title=Tool\r\n"
                    "3\\binary=%1/mods/ModA/tool.exe\r\n"
                    "3\\workingDirectory=Z:/author/folder\r\n"
                    "3\\arguments=-D:%2/Data/x.esm -O:%2/Data2\r\n"
                    "4\\title=Cmd\r\n"
                    "4\\binary=C:/Windows/System32/cmd.exe\r\n"
                    "4\\hide=true\r\n"
                    "5\\title=A folder\r\n"
                    "5\\binary=C:/Windows\r\n"
                    "6\\title=Loader\r\n"
                    "6\\binary=%2/skse64_loader.exe\r\n"
                    "6\\workingDirectory=%2/Data\r\n"
                    "6\\custom=true\r\n"
                    "size=6\r\n")
                    .arg(mo2, game);
  return ini.toUtf8();
}

void testInstall()
{
  Rig r("install");
  r.usualList();
  r.text("ini", "ModOrganizer.ini", listIni(), true);
  r.text("exe", "Stock Game\\SkyrimSE.exe", "MZ");
  r.text("cat", "categories.dat", "1|Armour||0\r\n");
  kit::write(r.root + "/current/categories.dat", "this instance's");
  r.core.m_settings.interfaceSettings.themeDone = true;
  r.core.m_settings.interfaceSettings.style     = QString("dark.qss");
  r.open();
  r.check();
  Driver driver;
  driver.press = "Later";
  r.installAs(driver, "Mine", r.install);

  CHECK(r.file("mods/ModA/a.esp") == "a plugin");
  CHECK(r.file("profiles/Main/modlist.txt") == "+ModA\r\n");
  CHECK(CreateInstanceDialog::made().size() == 1);
  const auto made = CreateInstanceDialog::made().at(0);
  CHECK(made.name == "Mine" && made.edition == "GOG");
  CHECK(QDir::fromNativeSeparators(made.paths.base) == r.install);
  CHECK(QDir::fromNativeSeparators(made.paths.downloads) == r.downloads);

  QSettings ini(r.ini(), QSettings::IniFormat);
  // the list's copy of the game and its profile
  CHECK(QDir::fromNativeSeparators(ini.value("gamePath").toString()) ==
        r.install + "/Stock Game");
  CHECK(ini.value("selected_profile").toByteArray() == "Second");
  CHECK(ini.value("Settings/mo2r_list_columns").toBool());
  // the programs that can work here
  const int n = ini.beginReadArray("customExecutables");
  QMap<QString, QMap<QString, QString>> programs;
  for (int i = 0; i < n; ++i) {
    ini.setArrayIndex(i);
    QMap<QString, QString> p;
    for (const QString& key : ini.childKeys()) {
      p.insert(key, ini.value(key).toString());
    }
    programs.insert(p.value("title"), p);
  }
  ini.endArray();
  CHECK((programs.keys() == QStringList{"Cmd", "Loader", "Tool"}));
  CHECK(programs["Tool"].value("workingDirectory").isEmpty());
  const QString args = QDir::fromNativeSeparators(programs["Tool"].value("arguments"));
  CHECK(args.contains(r.game + "/Content/x.esm") && args.contains(r.game + "/Data2"));
  CHECK(programs["Cmd"].value("hide") == "false");
  CHECK(QDir::fromNativeSeparators(programs["Loader"].value("workingDirectory")) ==
        r.game + "/Content");
  CHECK(!programs["Loader"].contains("custom"));
  // the list's categories, with an empty Nexus map; the theme is settled
  CHECK(kit::read(r.instances + "/Mine/categories.dat") == "1|Armour||0\r\n");
  CHECK(QFileInfo(r.instances + "/Mine/nexuscatmap.dat").isFile() &&
        QFileInfo(r.instances + "/Mine/nexuscatmap.dat").size() == 0);
  CHECK(ini.value("Settings/style").toString() == "dark.qss");
  CHECK(ini.value("first_start").toString() == "false");
  CHECK(g_infos.size() == 1 && g_infos.at(0).list == "Test List" &&
        g_infos.at(0).copyGameFiles);
  // the box, the summary kept with the install, and no restart for "Later"
  CHECK(driver.boxes.size() == 1);
  const QString box = driver.boxes.value(0);
  CHECK(box.contains("\"Test List\" is installed in the instance \"Mine\"."));
  CHECK(box.contains("Author tool") && box.contains("run from elsewhere"));
  const QByteArray summary =
      kit::read(Wabbajack::installStateFolder(r.install) + "/summary.txt");
  CHECK(summary.contains("installed and verified") && summary.contains("Author tool"));
  CHECK(g_restarted == 0 && InstanceManager::singleton().switched.isEmpty());
  CHECK(r.status().startsWith("Installed into "));

  // the finished folder isn't installed into again
  driver.steps.push_back([&](QDialog& d) {
    Question q{d};
    q.set("Again", r.install);
    CHECK(!q.ok()->isEnabled() && q.note().contains("isn't empty"));
    d.reject();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
}

// no ini of the list's: its first profile; this instance's categories; restarting
void testRestart()
{
  Rig r("restart");
  r.usualList();
  kit::write(r.root + "/current/categories.dat", "this instance's");
  kit::write(r.root + "/current/nexuscatmap.dat", "its map");
  r.open();
  r.check();
  Driver driver;
  driver.press = "Restart in the new instance";
  g_restarts   = false;
  r.installAs(driver, "Mine", r.install);
  QSettings ini(r.ini(), QSettings::IniFormat);
  CHECK(ini.value("selected_profile").toByteArray() == "Main");
  CHECK(kit::read(r.instances + "/Mine/categories.dat") == "this instance's");
  CHECK(kit::read(r.instances + "/Mine/nexuscatmap.dat") == "its map");
  CHECK(!ini.contains("Settings/style"));
  // MO2 couldn't close: the current instance stays
  CHECK(g_restarted == 1 && InstanceManager::singleton().switched.isEmpty());

  Rig again("restart2");
  again.usualList();
  again.open();
  again.check();
  again.installAs(driver, "Mine", again.install);
  CHECK(g_restarted == 1);
  CHECK((InstanceManager::singleton().switched ==
         QStringList{again.instances + "/Mine"}));
}

// the list's copy of the game that isn't there yet
void testStockGame()
{
  for (const bool listFills : {false, true}) {
    Rig r(listFills ? "stock-broken" : "stock-manual");
    r.usualList();
    r.text("ini", "ModOrganizer.ini", listIni(), true);
    r.text("readme", "Stock Game\\readme.txt", "copy the game here");
    if (listFills) {
      // the list brings the exe, and it doesn't come out: its archive hasn't got it
      const QByteArray other = r.archive("game.zip", {{"other", "x"}});
      r.spec.directives.append(wjkit::fromArchive(
          other, {"SkyrimSE.exe"}, "Stock Game\\SkyrimSE.exe", "MZ"));
    }
    r.open();
    r.check();
    Driver driver;
    driver.press = "Later";
    r.installAs(driver, "Mine", r.install);
    QSettings ini(r.ini(), QSettings::IniFormat);
    // the instance runs the real game meanwhile
    const QString gamePath = QDir::fromNativeSeparators(ini.value("gamePath").toString());
    if (!listFills) {
      CHECK(gamePath == r.game);
      CHECK(driver.boxes.value(0).contains("the game isn't there yet"));
    } else {
      CHECK(gamePath == r.game);
      CHECK(driver.boxes.value(0).contains(
          "should hold SkyrimSE.exe after the install, and it doesn't"));
      CHECK(driver.boxes.value(0).contains("SkyrimSE.exe: "));  // named as failed
    }
  }
}

// the instance can't be made; then installing again after a failed file goes on
void testAgain()
{
  Rig r("again");
  r.usualList();
  r.spec.blob("bad", "damaged");
  r.spec.directives.append(wjkit::inlineFile("bad", "mods\\ModA\\bad.txt", "expected"));
  r.open();
  r.check();
  Driver driver;
  driver.press = "Later";
  CreateInstanceDialog::fails() = true;
  r.installAs(driver, "Mine", r.install);
  CHECK(driver.boxes.size() == 1 &&
        driver.boxes.value(0).contains("The instance couldn't be created."));
  CHECK(r.status() == "Installed, but the instance couldn't be made.");
  CHECK(r.file("mods/ModA/a.esp") == "a plugin");

  CreateInstanceDialog::fails() = false;
  driver.boxes.clear();
  r.installAs(driver, "Mine", r.install);
  CHECK(CreateInstanceDialog::made().size() == 1);
  CHECK(driver.boxes.value(0).contains("bad.txt"));
  CHECK(kit::read(Wabbajack::installStateFolder(r.install) + "/summary.txt")
            .contains("bad.txt"));

  // the instance of the unfinished install stays as the user left it, and is the
  // one installing again goes on with
  QSettings(r.ini(), QSettings::IniFormat).setValue("Settings/mine", "kept");
  driver.boxes.clear();
  r.installAs(driver, "Mine", r.install);
  CHECK(CreateInstanceDialog::made().size() == 1);
  CHECK(QSettings(r.ini(), QSettings::IniFormat).value("Settings/mine").toString() ==
        "kept");
  CHECK(driver.boxes.size() == 1);

  // another list can't be mixed into it
  r.w->close();
  CHECK(waitUntil([&] {
    return r.w.isNull();
  }));
  r.spec.top["Name"] = "Another List";
  r.open();
  r.check();
  driver.steps.push_back([&](QDialog& d) {
    Question q{d};
    q.set("Another", r.install);
    CHECK(!q.ok()->isEnabled() && q.note().contains("unfinished install of another list"));
    d.reject();
  });
  r.button("wabbajackInstall")->click();
  pumpFor(100);
}

// every file is there and the instance can't be made: the next try only makes it
void testWithoutInstance()
{
  Rig r("without-instance");
  r.usualList();
  r.text("ini", "ModOrganizer.ini", "[General]\r\nselected_profile=Second\r\n", true);
  r.open();
  r.check();
  const QString state = Wabbajack::installStateFolder(r.install);
  Driver driver;
  driver.press = "Later";
  // what the question says of the folder
  const auto asked = [&](const QString& name) {
    QString note;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set(name, r.install);
      note = (q.ok()->isEnabled() ? "ok: " : "no: ") + q.note();
      d.reject();
    });
    r.button("wabbajackInstall")->click();
    pumpFor(100);
    return note;
  };
  CreateInstanceDialog::fails() = true;
  r.installAs(driver, "Mine", r.install);
  CHECK(r.status() == "Installed, but the instance couldn't be made.");
  CHECK(!Wabbajack::isFinishedInstall(r.install));

  // nothing is installed again: a file changed since stays as it is
  kit::write(r.install + "/mods/ModA/a.esp", "changed since");
  CHECK(asked("Mine").startsWith("ok: The list is already installed there"));
  CreateInstanceDialog::fails() = false;
  driver.boxes.clear();
  r.installAs(driver, "Mine", r.install);
  CHECK(CreateInstanceDialog::made().size() == 1);
  CHECK(r.file("mods/ModA/a.esp") == "changed since");
  CHECK(QSettings(r.ini(), QSettings::IniFormat).value("selected_profile").toString() ==
        "Second");
  CHECK(driver.boxes.size() == 1 &&
        driver.boxes.value(0).contains("is installed in the instance \"Mine\""));
  CHECK(kit::read(state + "/summary.txt").contains("installed and verified"));
  CHECK(r.status().startsWith("Installed into "));
  CHECK(Wabbajack::isFinishedInstall(r.install));
  CHECK(asked("Again").contains("isn't empty"));

  // MO2 closed right after making the instance: it stays and is filled in again
  QFile::remove(state + "/finished");
  driver.boxes.clear();
  r.installAs(driver, "Mine", r.install);
  CHECK(CreateInstanceDialog::made().size() == 1 && driver.boxes.size() == 1);
  CHECK(Wabbajack::isFinishedInstall(r.install));

  // the instance removed later, its folder kept; one moved to a portable instance is used
  InstanceManager::singleton().global.clear();
  CHECK(asked("Again").startsWith("ok: The list is already installed there"));
  InstanceManager::singleton().portable = {r.install};
  CHECK(asked("Again").contains("isn't empty"));
  InstanceManager::singleton().portable.clear();

  // marked finished by an older version, with no instance ever made: it installs again
  QFile::remove(state + "/complete");
  CHECK(asked("Again").contains("isn't empty"));  // it had one
  QFile::remove(state + "/ModOrganizer.ini");
  CHECK(asked("Again").startsWith("ok: About "));
  driver.boxes.clear();
  r.installAs(driver, "Again", r.install);
  CHECK(CreateInstanceDialog::made().size() == 2);
  CHECK(r.file("mods/ModA/a.esp") == "a plugin");
  CHECK(Wabbajack::isFinishedInstall(r.install));

  // another version of the list isn't the one installed there
  InstanceManager::singleton().global.clear();
  r.w->close();
  CHECK(waitUntil([&] {
    return r.w.isNull();
  }));
  r.spec.top["Version"] = "9.9.9";
  r.open();
  r.check();
  CHECK(asked("Another").contains("isn't empty"));
}

// an install that can't go on says why, and makes no instance
void testFailed()
{
  Rig r("failed");
  r.usualList();
  r.open();
  r.check();
  // something of the user's where the install keeps its state
  kit::write(Wabbajack::installStateFolder(r.install), "a file");
  Driver driver;
  r.installAs(driver, "Mine", r.install);
  CHECK(driver.boxes.size() == 1 &&
        driver.boxes.value(0).startsWith("The install failed: "));
  CHECK(r.status().startsWith("The install failed: "));
  CHECK(CreateInstanceDialog::made().empty());
  CHECK(kit::read(Wabbajack::installStateFolder(r.install)) == "a file");
  CHECK(r.button("wabbajackInstall")->isEnabled());
}

// an install that ends while MO2 asks about quitting (it goes on until quitting is
// certain) asks nothing over that question: the window says how it ended, and its box
// shows once the quit is cancelled; a quit that goes ahead shows nothing
void testEndsWhileQuitting()
{
  for (const bool fails : {false, true}) {
    Rig r(fails ? "quitting-failed" : "quitting");
    r.usualList();
    r.open();
    r.check();
    if (fails) {
      kit::write(Wabbajack::installStateFolder(r.install), "a file");
    }
    Driver driver;
    driver.press = "Restart in the new instance";
    g_exiting    = true;
    r.installAs(driver, "Mine", r.install);
    pumpFor(600);
    CHECK(driver.boxes.isEmpty());
    CHECK(g_restarted == 0 && InstanceManager::singleton().switched.isEmpty());
    CHECK(r.status().startsWith(fails ? "The install failed: " : "Installed into "));
    CHECK(CreateInstanceDialog::made().size() == (fails ? 0u : 1u));
    CHECK(r.button("wabbajackInstall")->text() == "Install");
    g_exiting = false;
    CHECK(waitUntil([&] {
      return !driver.boxes.isEmpty();
    }));
    CHECK(driver.boxes.size() == 1);
    CHECK(fails ? driver.boxes.value(0).startsWith("The install failed: ")
                : driver.boxes.value(0).contains("\" is installed in the instance \"Mine\"."));
    if (!fails) {
      CHECK(g_restarted == 1 && InstanceManager::singleton().switched.size() == 1);
    }
    pumpFor(600);
    CHECK(driver.boxes.size() == 1);
  }
  {
    Rig r("quitting-goes-ahead");
    r.usualList();
    r.open();
    r.check();
    Driver driver;
    g_exiting = true;
    r.installAs(driver, "Mine", r.install);
    g_exiting  = false;
    g_canClose = true;
    pumpFor(600);
    g_canClose = false;
    CHECK(driver.boxes.isEmpty() && g_restarted == 0);
    CHECK(r.status().startsWith("Installed into "));
  }
}

// Stop, closing the window and MO2 closing stop an install
void testStop()
{
  for (const QString way : {QString("button"), QString("close"), QString("quit")}) {
    Rig r("stop-" + way);
    r.usualList();
    for (int i = 0; i < 4000; ++i) {
      r.text(QString("f%1").arg(i), QString("mods\\Big\\f%1.txt").arg(i),
             QByteArray::number(i));
    }
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set("Mine", r.install);
      q.ok()->click();
    });
    r.button("wabbajackInstall")->click();
    CHECK(waitUntil([&] {
      return r.w->isInstalling();
    }));
    CHECK(r.w->isRunning());
    CHECK(waitUntil([&] {
      return r.button("wabbajackInstall")->text() == "Stop installing";
    }));
    CHECK(!r.button("wabbajackDownload")->isEnabled() &&
          !r.button("wabbajackCheck")->isEnabled());
    // Esc never stops it
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(r.w, &escape);
    CHECK(r.w->isVisible() && r.w->isInstalling());
    if (way == "button") {
      r.button("wabbajackInstall")->click();
      CHECK(waitUntil([&] {
        return !r.w->isInstalling();
      }));
      pumpFor(100);
      CHECK(r.status().startsWith("Install stopped."));
      CHECK(r.w->isVisible());
    } else if (way == "close") {
      r.w->close();
      CHECK(r.w && r.w->isVisible());
      CHECK(waitUntil([&] {
        return r.w.isNull();
      }));
    } else {
      r.w->stopInstallAndWait();
      CHECK(!r.w->isInstalling());
      pumpFor(100);
      // quitting can still be cancelled by a later question: the window says
      // what happened and can install again
      CHECK(r.status().startsWith("Install stopped."));
      CHECK(r.button("wabbajackInstall")->text() == "Install" &&
            r.button("wabbajackInstall")->isEnabled());
      CHECK(r.button("wabbajackCheck")->isEnabled());
      CHECK(!qApp->property("mo2r.wabbajackQuiet").toBool());
    }
    CHECK(CreateInstanceDialog::made().empty() && driver.boxes.isEmpty());
    CHECK(!Wabbajack::isFinishedInstall(r.install));
  }
}

// Download, Pause, the files a free account clicks and those only a browser gets,
// the rows' menu, retrying what failed and closing while it downloads
void testDownloading()
{
  Rig r("downloading");
  const QByteArray byHand = wjkit::zipOf({{"m", "manual"}});
  r.spec.archives.append(wjkit::archiveOf(
      byHand, "manual.zip",
      wjkit::withType("ManualDownloader, Wabbajack.Lib",
                      {{"Url", "https://manual.test/page"}, {"Prompt", "Get it"}})));
  const QByteArray fromNexus = wjkit::zipOf({{"n", "nexus"}});
  r.spec.archives.append(wjkit::archiveOf(
      fromNexus, "nexus.zip",
      wjkit::withType("NexusDownloader, Wabbajack.Lib",
                      {{"GameName", "SkyrimSpecialEdition"},
                       {"ModID", 7},
                       {"FileID", 9}})));
  const QByteArray direct = r.archive("direct.zip", {{"d", "direct"}}, false);
  r.spec.directives.append(
      wjkit::fromArchive(byHand, {"m"}, "mods\\M\\m", "manual"));
  r.spec.directives.append(
      wjkit::fromArchive(fromNexus, {"n"}, "mods\\N\\n", "nexus"));
  r.spec.directives.append(
      wjkit::fromArchive(direct, {"d"}, "mods\\D\\d", "direct"));
  r.open();
  auto* tree = r.w->findChild<QTreeWidget*>();
  const auto row = [&](const QString& name) -> QTreeWidgetItem* {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      if (tree->topLevelItem(i)->text(0) == name) {
        return tree->topLevelItem(i);
      }
    }
    return nullptr;
  };
  CHECK(row("manual.zip") && row("nexus.zip") && row("direct.zip"));
  CHECK(waitUntil([&] {
    return r.says("have to be downloaded in the browser");
  }));

  // a double click opens an archive's page
  emit tree->itemDoubleClicked(row("manual.zip"), 0);
  CHECK(g_host.urls.size() == 1 &&
        g_host.urls.value(0).toString() == "https://manual.test/page");

  // the menu: its page, and the file downloaded in the browser
  const auto menu = [&](const QString& name, const QString& entry) {
    bool enabled = false;
    QTimer::singleShot(40, r.w, [&, entry] {
      auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      CHECK(m != nullptr);
      if (!m) {
        return;
      }
      CHECK(r.w->hasModalOpen());
      QAction* target = nullptr;
      for (QAction* a : m->actions()) {
        if (a->text() == entry) {
          target  = a;
          enabled = a->isEnabled();
        }
      }
      m->close();
      if (target && target->isEnabled()) {
        target->trigger();
      }
    });
    emit tree->customContextMenuRequested(tree->visualItemRect(row(name)).center());
    pumpFor(200);
    return enabled;
  };
  CHECK(menu("manual.zip", "Open its page"));
  CHECK(g_host.urls.size() == 2);
  g_pickFile.clear();
  CHECK(menu("manual.zip", "Choose the downloaded file…"));
  CHECK(!QFileInfo::exists(r.downloads + "/manual.zip"));
  // a file of the user's that isn't it stays where it is
  wjkit::write(r.root + "/mine/other.zip", "not it");
  g_pickFile = r.root + "/mine/other.zip";
  CHECK(menu("manual.zip", "Choose the downloaded file…"));
  pumpFor(500);
  CHECK(kit::read(g_pickFile) == "not it" &&
        !QFileInfo::exists(r.downloads + "/manual.zip"));
  // the right one goes into the downloads folder
  wjkit::write(r.root + "/mine/manual (1).zip", byHand);
  g_pickFile = r.root + "/mine/manual (1).zip";
  CHECK(menu("manual.zip", "Choose the downloaded file…"));
  CHECK(waitUntil([&] {
    return QFileInfo(r.downloads + "/manual.zip").size() == byHand.size();
  }));
  CHECK(kit::read(r.downloads + "/manual.zip") == byHand);

  // Download: a free account's Nexus file waits for its click
  g_host.urls.clear();
  CHECK(!r.button("wabbajackNext")->isVisibleTo(r.w));
  r.button("wabbajackDownload")->click();
  CHECK(waitUntil([&] {
    return r.button("wabbajackNext")->isVisibleTo(r.w);
  }));
  CHECK(r.button("wabbajackDownload")->text() == "Pause" && r.w->isRunning());
  CHECK(qApp->property("mo2r.wabbajackQuiet").toBool());
  CHECK(!r.button("wabbajackInstall")->isEnabled() &&
        !r.button("wabbajackCheck")->isEnabled());
  CHECK(!g_host.urls.isEmpty() &&
        g_host.urls.value(0).toString().contains("/mods/7?tab=files&file_id=9"));
  const int before = int(g_host.urls.size());
  r.button("wabbajackNext")->click();
  CHECK(g_host.urls.size() == before + 1);
  // Esc doesn't close a window that downloads
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(r.w, &escape);
  pumpFor(50);
  CHECK(r.w && r.w->isVisible());
  // the browser's link for it is taken; another one isn't
  CHECK(!r.w->claimNxm("nxm://skyrimspecialedition/mods/1/files/1"));
  CHECK(r.w->claimNxm("nxm://skyrimspecialedition/mods/7/files/9?key=k&expires=1"));
  pumpFor(1700);
  r.button("wabbajackDownload")->click();
  CHECK(waitUntil([&] {
    return r.button("wabbajackDownload")->text() == "Download";
  }));
  CHECK(!r.w->isRunning());

  // closing while it downloads: paused, and opened again at the next start
  r.button("wabbajackDownload")->click();
  CHECK(waitUntil([&] {
    return r.w->isRunning();
  }));
  r.button("wabbajackClose")->click();
  CHECK(waitUntil([&] {
    return r.w.isNull();
  }));
  CHECK(Dialog::resumeList() == r.listPath);
  // opened and closed without downloading: not any more
  r.open();
  r.w->close();
  CHECK(waitUntil([&] {
    return r.w.isNull();
  }));
  CHECK(Dialog::resumeList().isEmpty());

  // what fails can be tried again
  g_host.refuse = true;
  r.open();
  r.button("wabbajackDownload")->click();
  CHECK(waitUntil([&] {
    return r.button("wabbajackDownload")->text() == "Pause";
  }));
  pumpFor(500);
  r.button("wabbajackDownload")->click();
  CHECK(waitUntil([&] {
    return r.button("wabbajackRetry")->isVisibleTo(r.w);
  }));
  const int asked = g_host.asked;
  r.button("wabbajackRetry")->click();
  CHECK(waitUntil([&] {
    return g_host.asked > asked;
  }));

  // Nexus' request limit: said, and the downloads pause
  g_host.refuse = false;
  g_host.limit  = true;
  CHECK(r.w->claimNxm("nxm://skyrimspecialedition/mods/7/files/9"));
  CHECK(waitUntil([&] {
    return !r.w->isRunning() &&
           r.button("wabbajackDownload")->text() == "Download";
  }));
  CHECK(r.status().contains("request limit was reached"));
  g_host.limit = false;
}

void testAskFile()
{
  Rig r("askfile");
  g_pickFile.clear();
  CHECK(Dialog::askFile(nullptr).isEmpty());
  CHECK(!GlobalSettings::value("Wabbajack/lastListFolder").isValid());
  g_pickFile = r.root + "/some/list.wabbajack";
  CHECK(Dialog::askFile(nullptr) == g_pickFile);
  CHECK(GlobalSettings::value("Wabbajack/lastListFolder").toString() == r.root + "/some");

  // the list to open again at the next start is the instance's, and only a list
  GlobalSettings::setValue("Wabbajack/resumeList", "old");
  CHECK(Dialog::resumeList().isEmpty());
  CHECK(!GlobalSettings::value("Wabbajack/resumeList").isValid());
  r.usualList();
  r.spec.write(r.listPath);
  QSettings(r.core.m_settings.file, QSettings::IniFormat)
      .setValue("Settings/wabbajack_resume_list", r.listPath);
  CHECK(Dialog::resumeList() == r.listPath);
}

// ---- every kind of source and of work a list can have

QPushButton* byText(QWidget* w, const QString& text)
{
  for (auto* b : w->findChildren<QPushButton*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  return nullptr;
}

QTreeWidgetItem* row(QTreeWidget* tree, const QString& name)
{
  const auto found = tree->findItems(name, Qt::MatchExactly, 0);
  return found.value(0);
}

// the menu the archive list opens at a place: its entries
QStringList menuAt(QTreeWidget* tree, const QPoint& pos)
{
  QStringList entries;
  QTimer closer;
  QObject::connect(&closer, &QTimer::timeout, [&] {
    if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      for (QAction* a : menu->actions()) {
        entries << a->text();
      }
      menu->close();
    }
  });
  closer.start(10);
  emit tree->customContextMenuRequested(pos);
  pumpFor(60);
  return entries;
}

void testEverySource()
{
  Rig r("sources");
  const auto add = [&](const QString& name, const char* type, QJsonObject state = {}) {
    r.spec.archives.append(wjkit::archiveOf(
        name.toUtf8(), name, wjkit::withType(type, std::move(state))));
  };
  add("nexus.zip", "NexusDownloader, Wabbajack.Lib",
      {{"GameName", "skyrimspecialedition"},
       {"ModID", 1},
       {"FileID", 2},
       {"Name", "A mod's name"},
       {"Version", "2.5"},
       {"Author", "Someone"}});
  add("cdn.zip", "WabbajackCDNDownloader+State, Wabbajack.Lib",
      {{"Url", "https://wabbajack.b-cdn.net/x"}});
  add("game.esm", "GameFileSourceDownloader, Wabbajack.Lib",
      {{"Game", "SkyrimSpecialEdition"},
       {"GameFile", "Data/game.esm"},
       {"GameVersion", "1.5.97.0"}});
  add("drive.zip", "GoogleDriveDownloader, Wabbajack.Lib", {{"Id", "abc"}});
  add("mega.zip", "MegaDownloader, Wabbajack.Lib",
      {{"Url", "https://mega.test/x"}});
  add("fire.zip", "MediaFireDownloader, Wabbajack.Lib",
      {{"Url", "https://mediafire.test/x"}});
  add("moddb.zip", "ModDBDownloader, Wabbajack.Lib",
      {{"Url", "https://moddb.test/x"}});
  add("forum.zip", "LoversLabOAuthDownloader, Wabbajack.Lib",
      {{"IPS4Url", "https://forum.test/x"}});
  add("bethesda.zip", "BethesdaNetDownloader, Wabbajack.Lib");
  add("strange.zip", "SomeNewDownloader, Wabbajack.Lib");
  r.spec.archives.append(
      wjkit::archiveOf("none", "nostate.zip", QJsonObject()));
  // the list's own Mod Organizer, used only for its files
  const QByteArray mo2 = r.archive("Mod.Organizer.7z",
                                   {{"ModOrganizer.exe", "MZ"}});
  r.spec.directives.append(wjkit::fromArchive(mo2, {"ModOrganizer.exe"},
                                              "ModOrganizer.exe", "MZ"));
  const QByteArray big = "not here";
  QJsonObject huge     = wjkit::archiveOf(
      big, "huge.zip",
      wjkit::withType("HttpDownloader, Wabbajack.Lib",
                      {{"Url", "https://files.test/huge.zip"}}));
  huge["Size"] = double(900) * 1024 * 1024 * 1024 * 1024;
  r.spec.archives.append(huge);
  r.spec.directives.append(
      wjkit::fromArchive(big, {"a"}, "mods\\Big\\a", "a"));
  // work of every kind, and parts that aren't known
  for (const char* type :
       {"PatchedFromArchive, Wabbajack.Lib", "TransformedTexture, Wabbajack.Lib",
        "CreateBSA, Wabbajack.Lib", "MergedPatch, Wabbajack.Lib",
        "Hologram, Wabbajack.Lib"}) {
    r.spec.directives.append(QJsonObject{{"$type", type},
                                         {"To", QString("mods\\Work\\") + type[0]},
                                         {"Hash", wjkit::b64("w")},
                                         {"Size", 1}});
  }
  r.text("plugin", "plugins\\extra.py", "print()");
  QImage picture(64, 36, QImage::Format_ARGB32);
  picture.fill(Qt::darkGreen);
  QBuffer buffer(&r.spec.image);
  buffer.open(QIODevice::WriteOnly);
  picture.save(&buffer, "PNG");
  r.open();

  auto* image = r.w->findChild<QLabel*>("wabbajackImage");
  CHECK(image->isVisibleTo(r.w) && !image->pixmap().isNull());
  CHECK(r.says("1 files from Wabbajack's servers"));
  CHECK(r.says("1 files taken from the game's own folder"));
  CHECK(r.says("files from sources MO2 Revamped doesn't know"));
  CHECK(r.says("1 patched") && r.says("1 BSA archives built") &&
        r.says("1 textures resized") && r.says("1 zEdit merges"));
  CHECK(r.says("The list was made with version 1.5.97.0; you have 1.6.1170.0."));
  CHECK(r.says("The list brings its own Mod Organizer (1 files)"));
  CHECK(r.says("It adds Mod Organizer plugins: extra.py."));
  CHECK(r.says("Parts MO2 Revamped doesn't know yet: ") && r.says("Hologram"));

  auto* tree = r.w->findChild<QTreeWidget*>("wabbajackArchiveList");
  const auto source = [&](const QString& name) {
    QTreeWidgetItem* item = row(tree, name);
    return item != nullptr ? item->text(1) : QString();
  };
  CHECK(source("nexus.zip") == "Nexus Mods");
  CHECK(source("cdn.zip") == "Wabbajack servers");
  CHECK(source("game.esm") == "Game folder");
  CHECK(source("drive.zip") == "Google Drive");
  CHECK(source("mega.zip") == "MEGA");
  CHECK(source("fire.zip") == "MediaFire");
  CHECK(source("moddb.zip") == "ModDB");
  CHECK(source("forum.zip") == "Forum site");
  CHECK(source("bethesda.zip") == "Bethesda.net");
  CHECK(source("strange.zip") == "SomeNewDownloader");
  CHECK(source("nostate.zip") == "Unknown");
  CHECK(source("Mod.Organizer.7z") == "Mod Organizer (not used)");
  const QString nexusTip = row(tree, "nexus.zip")->toolTip(0);
  CHECK(nexusTip.contains("A mod's name 2.5") && nexusTip.contains("by Someone"));
  CHECK(row(tree, "game.esm")->toolTip(0).contains("Data\\game.esm"));

  // the room the downloads still need
  CHECK(waitUntil([&] {
    return r.says("Not enough for the");
  }));
  // the game file isn't there: named, once the rest is down
  CHECK(r.button("wabbajackInstall")->toolTip().contains("archives the list uses"));

  // menus: none over nothing, a file of the game or the list's own Mod Organizer
  CHECK(menuAt(tree, QPoint(-5, -5)).isEmpty());
  for (const char* name : {"game.esm", "Mod.Organizer.7z"}) {
    tree->scrollToItem(row(tree, name));
    CHECK(menuAt(tree, tree->visualItemRect(row(tree, name)).center()).isEmpty());
  }
  tree->scrollToItem(row(tree, "drive.zip"));
  CHECK(menuAt(tree, tree->visualItemRect(row(tree, "drive.zip")).center())
            .contains("Open its page"));
}

// the game's files a list takes: named when they are missing or another version
void testGameFiles()
{
  Rig r("gamefiles");
  r.usualList();
  const QByteArray esm = "the author's master";
  r.spec.archives.append(wjkit::archiveOf(
      esm, "Master.esm",
      wjkit::withType("GameFileSourceDownloader, Wabbajack.Lib",
                      {{"GameFile", "Content/Master.esm"}})));
  r.spec.directives.append(
      wjkit::fromArchive(esm, {}, "mods\\Game\\Master.esm", esm));
  r.open();
  r.button("wabbajackCheck")->click();
  CHECK(waitUntil([&] {
    return r.button("wabbajackInstall")->toolTip().startsWith("The list takes");
  }));
  CHECK(r.button("wabbajackInstall")->toolTip().contains("Content\\Master.esm"));
  CHECK(!r.button("wabbajackInstall")->isEnabled());
}

// what the window does when told things at odd moments
void testOddMoments()
{
  {
    Rig r("moments");
    r.usualList();
    r.open();
    r.check();
    auto* queue = r.w->findChild<Wabbajack::DownloadQueue*>();
    CHECK(queue != nullptr);
    if (queue == nullptr) {
      return;
    }
    // one row changed, or one that isn't there
    emit queue->entryChanged(0);
    emit queue->entryChanged(1000);
    pumpFor(400);
    auto* tree = r.w->findChild<QTreeWidget*>("wabbajackArchiveList");
    CHECK(!tree->topLevelItem(0)->text(3).isEmpty());
    // the downloads end while the window is behind another
    {
      QWidget other;
      other.show();
      other.activateWindow();
      pumpFor(50);
      CHECK(!r.w->isActiveWindow());
      emit queue->runFinished();
    }
    // a downloads folder on a drive that isn't there: no free space to tell
    auto* chosen = r.w->findChild<QLineEdit*>("wabbajackFolder");
    chosen->setText(QStringLiteral("Q:\\nowhere"));
    emit chosen->editingFinished();
    CHECK(waitUntil([&] {
      return !r.says("Free space in the downloads folder's drive");
    }));
    // nothing waits for a click
    r.button("wabbajackNext")->click();
    CHECK(r.status() == "No Nexus file waits for a click.");
  }
  {
    // while the files are checked: the folder can't change, the button stops it, and
    // Install does nothing though it still shows as ready
    Rig r("checking");
    r.usualList();
    r.open();
    auto* queue = r.w->findChild<Wabbajack::DownloadQueue*>();
    auto* folder = r.w->findChild<QLineEdit*>("wabbajackFolder");
    r.button("wabbajackCheck")->click();
    CHECK(queue->isChecking());
    folder->setText(QDir::toNativeSeparators(r.root + "/elsewhere"));
    emit folder->editingFinished();
    CHECK(QDir::fromNativeSeparators(folder->text()) == r.downloads);
    r.button("wabbajackInstall")->setEnabled(true);
    r.button("wabbajackInstall")->click();
    CHECK(!r.w->isInstalling() && !r.w->hasModalOpen());
    r.button("wabbajackCheck")->click();
    CHECK(waitUntil([&] {
      return !queue->isChecking();
    }));
  }
  {
    // closed while the folder is being chosen
    Rig r("closed-picking");
    r.usualList();
    r.open();
    g_pickDir      = r.root + "/picked";
    g_whilePicking = [&] {
      delete r.w.data();
    };
    byText(r.w, "Choose…")->click();
    CHECK(r.w.isNull());
  }
}

// a list too long for any folder, too large for any drive, or without a usable name; and
// a display Windows says nothing about
void testImpossibleInstalls()
{
  {
    Rig r("toolong");
    r.usualList();
    r.text("long", "mods\\" + QString(300, 'x'), "x");
    r.spec.top["Name"] = "...";
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      CHECK(q.name()->text() == "Wabbajack list");
      q.set("Mine", r.root + "/new");
      CHECK(!q.ok()->isEnabled() &&
            q.note().contains("The list has paths too long for Windows"));
      d.reject();
    });
    r.button("wabbajackInstall")->click();
    CHECK(driver.steps.empty());
  }
  {
    Rig r("toobig");
    r.usualList();
    QJsonObject big = wjkit::inlineFile("big", "mods\\Big\\file", "x");
    big["Size"]     = double(900) * 1024 * 1024 * 1024 * 1024;
    r.spec.blob("big", "x");
    r.spec.directives.append(big);
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set("Mine", r.root + "/new");
      CHECK(!q.ok()->isEnabled() && q.note().contains("Not enough free space there"));
      d.reject();
    });
    r.button("wabbajackInstall")->click();
    CHECK(driver.steps.empty());
  }
  {
    Rig r("nodisplay");
    r.usualList();
    r.open();
    r.check();
    Driver driver;
    driver.press    = "Later";
    g_noDisplayMode = true;
    r.installAs(driver, "Mine", r.install);
    g_noDisplayMode = false;
    CHECK(r.file("mods/ModA/a.esp") == "a plugin");
  }
  {
    // the window removed in the middle of its install: the install ends with it
    Rig r("removed");
    r.usualList();
    for (int i = 0; i < 4000; ++i) {
      r.text(QString("f%1").arg(i), QString("mods\\Big\\f%1.txt").arg(i),
             QByteArray::number(i));
    }
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set("Mine", r.install);
      q.ok()->click();
    });
    r.button("wabbajackInstall")->click();
    CHECK(waitUntil([&] {
      return r.w->isInstalling();
    }));
    delete r.w.data();
    CHECK(!Wabbajack::isFinishedInstall(r.install));
    CHECK(CreateInstanceDialog::made().empty());
  }
}

// the list's programs: its own Explorer++'s with MO2 Revamped's, a data folder that is
// the game's, a program in the game's folder, and a list without programs
void testPrograms()
{
  const QString own = QCoreApplication::applicationDirPath() + "/explorer++";
  const bool had    = QFileInfo::exists(own);
  CHECK(!had);
  kit::write(own + "/Explorer++.exe", "MZ");
  {
    Rig r("programs");
    r.usualList();
    QDir().mkpath(r.game + "/Data");
    const QString ini =
        "[General]\r\n[customExecutables]\r\n"
        "1\\title=Browse mods\r\n"
        "1\\binary={--||MO2_PATH_MAGIC_FORWARD||--}/explorer++/Explorer++.exe\r\n"
        "1\\workingDirectory={--||MO2_PATH_MAGIC_FORWARD||--}/explorer++\r\n"
        "2\\title=In game\r\n"
        "2\\binary={--||GAME_PATH_MAGIC_FORWARD||--}/tool.exe\r\n"
        "2\\workingDirectory={--||GAME_PATH_MAGIC_FORWARD||--}/later\r\n"
        "2\\arguments=-D:{--||GAME_PATH_MAGIC_FORWARD||--}/Data\r\n"
        "3\\title=Browse game\r\n"
        "3\\binary={--||MO2_PATH_MAGIC_FORWARD||--}/explorer++/Explorer++.exe\r\n"
        "size=3\r\n";
    r.text("ini", "ModOrganizer.ini", ini.toUtf8(), true);
    r.open();
    r.check();
    Driver driver;
    driver.press = "Later";
    r.installAs(driver, "Mine", r.install);
    QSettings made(r.ini(), QSettings::IniFormat);
    const int n = made.beginReadArray("customExecutables");
    QMap<QString, QMap<QString, QString>> programs;
    for (int i = 0; i < n; ++i) {
      made.setArrayIndex(i);
      QMap<QString, QString> p;
      for (const QString& key : made.childKeys()) {
        p.insert(key, made.value(key).toString());
      }
      programs.insert(p.value("title"), p);
    }
    made.endArray();
    CHECK(QDir::fromNativeSeparators(programs["Browse mods"].value("binary")) ==
          own + "/Explorer++.exe");
    CHECK(QDir::fromNativeSeparators(
              programs["Browse mods"].value("workingDirectory")) == own);
    CHECK(programs["Browse game"].value("workingDirectory").isEmpty());
    CHECK(QDir::fromNativeSeparators(programs["In game"].value("workingDirectory")) ==
          r.game + "/later");
    CHECK(QDir::fromNativeSeparators(programs["In game"].value("arguments")) ==
          "-D:" + r.game + "/Data");
  }
  QDir(own).removeRecursively();
  {
    Rig r("noprograms");
    r.usualList();
    r.text("ini", "ModOrganizer.ini", "[General]\r\nfirst_start=false\r\n", true);
    r.open();
    r.check();
    Driver driver;
    driver.press = "Later";
    r.installAs(driver, "Mine", r.install);
    QSettings made(r.ini(), QSettings::IniFormat);
    CHECK(made.beginReadArray("customExecutables") == 0);
  }
}

// the edition of the game, taken from where it is installed
void testEditions()
{
  struct Case
  {
    const char* folder;
    QStringList variants;
    const char* edition;
  };
  const Case cases[] = {
      {"steamapps/common/Skyrim", {"Regular", "Steam"}, "Steam"},
      {"goglibrary/Skyrim", {"Regular", "GOG"}, "GOG"},
      {"epicgames/Skyrim", {"Regular", "Epic Games"}, "Epic Games"},
      {"epicgames2/Skyrim", {"Regular", "Other"}, ""},
  };
  int i = 0;
  for (const Case& c : cases) {
    Rig r(QString("edition%1").arg(i++));
    r.usualList();
    r.skyrim.dir      = r.root + "/" + c.folder;
    r.skyrim.variants = c.variants;
    QDir().mkpath(r.skyrim.dir + "/Content");
    r.core.managed = nullptr;
    r.open();
    r.check();
    Driver driver;
    driver.press = "Later";
    r.installAs(driver, "Mine", r.install);
    CHECK(CreateInstanceDialog::made().size() == 1);
    CHECK(!CreateInstanceDialog::made().empty() &&
          CreateInstanceDialog::made()[0].edition == c.edition);
  }
}

// what goes wrong while the instance is made, and what the summary says of the rest
void testInstanceOddities()
{
  {
    // the categories and their map can't be put in the instance
    Rig r("categories");
    r.usualList();
    r.text("cat", "categories.dat", "1|Armour||0\r\n");
    r.text("map", "nexuscatmap.dat", "1|Armour|54\r\n");
    const QByteArray esm = "master";
    kit::write(r.game + "/Content/Master.esm", esm);
    r.spec.archives.append(wjkit::archiveOf(
        esm, "Master.esm",
        wjkit::withType("GameFileSourceDownloader, Wabbajack.Lib",
                        {{"GameFile", "Content/Master.esm"},
                         {"GameVersion", "1.5.97.0"}})));
    r.spec.directives.append(
        wjkit::fromArchive(esm, {}, "mods\\Game\\Master.esm", esm));
    const QByteArray mo2 = r.archive("Mod.Organizer.7z", {{"ModOrganizer.exe", "MZ"}});
    r.spec.directives.append(wjkit::fromArchive(mo2, {"ModOrganizer.exe"},
                                                "ModOrganizer.exe", "MZ"));
    r.spec.directives.append(QJsonObject{{"$type", "Hologram, Wabbajack.Lib"},
                                         {"To", "mods\\Work\\h"},
                                         {"Hash", wjkit::b64("h")},
                                         {"Size", 1}});
    r.text("plugin", "plugins\\extra.py", "print()");
    r.open();
    r.check();
    Driver driver;
    driver.press = "Later";
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set("Mine", r.install);
      q.ok()->click();
    });
    r.button("wabbajackInstall")->click();
    // folders where the instance's files go
    QDir().mkpath(r.instances + "/Mine/categories.dat/in");
    QDir().mkpath(r.instances + "/Mine/nexuscatmap.dat/in");
    CHECK(waitUntil([&] {
      return !r.w->isInstalling();
    }));
    pumpFor(100);
    CHECK(g_infos.size() == 1 && g_infos[0].gameVersion == "1.5.97.0");
    CHECK(kit::logHas("the list's categories couldn't be copied", false));
    CHECK(kit::logHas("Nexus category map couldn't be copied", false));
    CHECK(kit::logHas("couldn't be written", false));
    const QString box = driver.boxes.value(0);
    CHECK(box.contains("1 files of the list's own Mod Organizer left out."));
    CHECK(box.contains("Not done yet by MO2 Revamped:"));
    CHECK(box.contains("MO2 plugins the list adds, set aside in") &&
          box.contains("extra.py"));
  }
  {
    // the game's plugin gone when the install ends
    Rig r("plugingone");
    r.usualList();
    r.open();
    r.check();
    Driver driver;
    driver.steps.push_back([&](QDialog& d) {
      Question q{d};
      q.set("Mine", r.install);
      q.ok()->click();
    });
    r.button("wabbajackInstall")->click();
    r.core.m_plugins.games.clear();
    CHECK(waitUntil([&] {
      return !r.w->isInstalling();
    }));
    pumpFor(100);
    CHECK(r.status() == "Installed, but the instance couldn't be made.");
    CHECK(CreateInstanceDialog::made().empty());
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("wabbajackinstall_test");
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  MOBase::shell::SetUrlHandler("mo2r-test-no-browser.exe \"%1\"");

  const std::pair<const char*, void (*)()> parts[] = {
      {"AskFile", testAskFile},
      {"Shows", testShows},
      {"NoGame", testNoGame},
      {"Question", testQuestion},
      {"ProposedFolder", testProposedFolder},
      {"GamePrograms", testGamePrograms},
      {"Install", testInstall},
      {"Restart", testRestart},
      {"Downloading", testDownloading},
      {"StockGame", testStockGame},
      {"Again", testAgain},
      {"WithoutInstance", testWithoutInstance},
      {"Failed", testFailed},
      {"EndsWhileQuitting", testEndsWhileQuitting},
      {"Stop", testStop},
      {"EverySource", testEverySource},
      {"GameFiles", testGameFiles},
      {"OddMoments", testOddMoments},
      {"ImpossibleInstalls", testImpossibleInstalls},
      {"Programs", testPrograms},
      {"Editions", testEditions},
      {"InstanceOddities", testInstanceOddities},
  };
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }

  return kit::finish("wabbajackinstall_test");
}

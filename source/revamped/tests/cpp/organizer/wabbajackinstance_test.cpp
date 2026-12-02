// MO2 Revamped: tests for wabbajackinstance.cpp (not shipped): what an instance made from a
// Wabbajack list keeps in its ini, the notice on its first opening, the question before a
// program starts on another game version, and the manual steps (copying into the game's
// folder with backups, patchers, readmes). The windows are FluentContentDialog stand-ins
// (plain QDialogs with the same members) answered by a timer that runs in their own event
// loop; the host (wabbajackinstancehost.h) is a fake that keeps what it was asked to open.
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajackinstance_test
#include "wabbajackinstance.h"

#include "fluentdialogs.h"
#include "testkit.h"
#include "wabbajackfiles.h"
#include "wabbajackinstaller.h"
#include "wabbajackinstancehost.h"

#include <iplugingame.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <deque>
#include <functional>
#include <set>
#include <thread>

using kit::read;
using kit::write;

// ---- FluentContentDialog, without the Fluent pass (fluentdialogs.cpp isn't built here)

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setWordWrap(true);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  if (primary && !m_hasDefault) {
    button->setDefault(true);
    m_hasDefault = true;
  }
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// ---- what wabbajackinstaller.cpp (not built here: it needs the archive, BSA and texture
// libraries) tells about an install folder; the same reading as there

namespace Wabbajack
{
bool isFinishedInstall(const QString& installFolder)
{
  return QFileInfo::exists(QDir(installStateFolder(installFolder)).filePath("finished"));
}

QStringList byHandFolders(const QString& installFolder)
{
  QStringList result;
  for (const QString& dir :
       QDir(installFolder).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (dir.startsWith(u"__") || dir.compare(u"Game Folder Files", Qt::CaseInsensitive) == 0 ||
        dir.compare(u"Manual Game Files", Qt::CaseInsensitive) == 0) {
      result.append(dir);
    }
  }
  return result;
}
}  // namespace Wabbajack

namespace
{
// ---- fakes

class FakeGame : public MOBase::IPluginGame
{
public:
  QString ver;
  QString directory;
  QString binary = "game.exe";

  QString gameName() const override { return "Fake"; }
  QString displayGameName() const override { return "Fake"; }
  QString gameShortName() const override { return "Fake"; }
  QString gameNexusName() const override { return "fake"; }
  QStringList validShortNames() const override { return {}; }

  bool init(MOBase::IOrganizer*) override { return {}; }
  QString name() const override { return {}; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return {}; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return QDir(directory); }
  QDir dataDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return binary; }
  int nexusGameID() const override { return {}; }
  bool looksValid(QDir const&) const override { return {}; }
  QString gameVersion() const override { return ver; }
  QString getLauncherName() const override { return {}; }
};

class FakeHost : public IWabbajackInstanceHost
{
public:
  QString ini, base, mods;
  FakeGame* game = nullptr;
  std::vector<std::tuple<QString, QString, int>> active;
  std::vector<QUrl> opened;
  std::vector<QString> explored;
  std::vector<std::pair<QString, QString>> started;
  bool startResult = true;

  QString settingsFile() const override { return ini; }
  QString baseFolder() const override { return base; }
  QString modsFolder() const override { return mods; }
  const MOBase::IPluginGame* managedGame() const override { return game; }
  std::vector<std::tuple<QString, QString, int>> activeMods() const override { return active; }
  void openUrl(const QUrl& url) override { opened.push_back(url); }
  void explore(const QString& folder) override { explored.push_back(folder); }
  bool startProgram(const QString& program, const QString& folder) override
  {
    started.emplace_back(program, folder);
    return startResult;
  }
};

// ---- the answers: one action for each dialog that opens, in order; the dialog is rejected
// when the action leaves it open (or when there is none)

using Action = std::function<void(QDialog*)>;
std::deque<Action> g_script;
struct Seen
{
  QString name, title, text;
};
std::vector<Seen> g_seen;
std::set<QDialog*> g_handled;

QPushButton* button(QDialog* dialog, const QString& text)
{
  // a button's access key (&) doesn't count: "Start anyway" finds "&Start anyway"
  for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
    if (b->text() == text || QString(b->text()).remove(u'&') == text) {
      return b;
    }
  }
  return nullptr;
}

void click(QDialog* dialog, const QString& text)
{
  QPushButton* b = button(dialog, text);
  if (b == nullptr) {
    std::printf("no button '%s' in %s\n", qPrintable(text), qPrintable(dialog->objectName()));
    CHECK(b != nullptr);
    return;
  }
  b->click();
}

QString allText(QDialog* dialog)
{
  QStringList texts;
  for (QLabel* l : dialog->findChildren<QLabel*>()) {
    texts << l->text();
  }
  return texts.join(" | ");
}

void answerTick()
{
  auto* dialog = dynamic_cast<FluentContentDialog*>(QApplication::activeModalWidget());
  if (dialog == nullptr || g_handled.count(dialog) > 0) {
    return;
  }
  g_handled.insert(dialog);
  g_seen.push_back({dialog->objectName(), dialog->windowTitle(), allText(dialog)});
  if (std::getenv("MO2R_WJI_LOG") != nullptr) {
    std::printf("dialog %s | %s\n", qPrintable(dialog->objectName()), qPrintable(dialog->windowTitle()));
  }
  Action action;
  if (!g_script.empty()) {
    action = g_script.front();
    g_script.pop_front();
  }
  // not inside the ticker's own slot: a timer doesn't fire while its slot runs, and an action
  // can open the next dialog
  QTimer::singleShot(0, dialog, [dialog, action] {
    if (action) {
      action(dialog);
    }
    if (dialog->isVisible()) {
      dialog->reject();
    }
    g_handled.erase(dialog);
  });
}

// answers the next dialog by pressing a button
Action press(const QString& text)
{
  return [text](QDialog* d) { click(d, text); };
}

void expect(const char* what, size_t shown)
{
  const bool ok = g_seen.size() == shown;
  if (!ok) {
    std::printf("%s: %zu dialogs, wanted %zu\n", what, g_seen.size(), shown);
    for (const Seen& s : g_seen) {
      std::printf("   %s | %s\n", qPrintable(s.name), qPrintable(s.title));
    }
  }
  CHECK(ok);
}

void reset()
{
  g_script.clear();
  g_seen.clear();
}

// ---- a held file: nobody else can open it (or delete it) while it lives

class Hold
{
public:
  explicit Hold(const QString& path, DWORD share = 0)
  {
    m_handle = CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()),
                           GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
  }
  ~Hold()
  {
    if (m_handle != INVALID_HANDLE_VALUE) {
      CloseHandle(m_handle);
    }
  }
  bool ok() const { return m_handle != INVALID_HANDLE_VALUE; }

private:
  HANDLE m_handle = INVALID_HANDLE_VALUE;
};

// takes a file the moment it appears, so that the rename of it fails
class Grabber
{
public:
  explicit Grabber(const QString& path) : m_path(path)
  {
    m_thread = std::thread([this] {
      const std::wstring native = QDir::toNativeSeparators(m_path).toStdWString();
      while (!m_stop.load()) {
        if (m_handle == INVALID_HANDLE_VALUE) {
          m_handle = CreateFileW(native.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
        } else {
          Sleep(1);
        }
      }
    });
  }
  ~Grabber()
  {
    m_stop = true;
    m_thread.join();
    if (m_handle != INVALID_HANDLE_VALUE) {
      CloseHandle(m_handle);
    }
  }
  bool grabbed() const { return m_handle != INVALID_HANDLE_VALUE; }

private:
  QString m_path;
  std::atomic_bool m_stop{false};
  HANDLE m_handle = INVALID_HANDLE_VALUE;
  std::thread m_thread;
};

// ---- an instance in a scratch folder

struct Env
{
  QString root, base, mods, gameDir;
  FakeGame game;
  FakeHost host;

  explicit Env(const QString& name)
  {
    root    = kit::scratch(name);
    base    = root + "/inst";
    mods    = base + "/mods";
    gameDir = root + "/game";
    QDir().mkpath(mods);
    QDir().mkpath(gameDir);
    host.ini  = base + "/ModOrganizer.ini";
    host.base = base;
    host.mods = mods;
    host.game = &game;
    game.directory = gameDir;
  }

  // an ini that says what the list was and wants
  void info(const QString& list, const QString& version, const QString& readme = {},
            const QStringList& folders = {})
  {
    Wabbajack::writeInstanceInfo(host.ini, {list, version, readme, folders});
  }
  void finish() { write(QDir(Wabbajack::installStateFolder(base)).filePath("finished")); }
  void folder(const QString& name, const QStringList& files)
  {
    for (const QString& f : files) {
      write(base + "/" + name + "/" + f, "list " + f.toUtf8());
    }
  }
  bool noticePending() const
  {
    return QSettings(host.ini, QSettings::IniFormat).value("Wabbajack/notice_pending").toBool();
  }
};

// ---- scenarios

void testInfo()
{
  Env e("wjinst-info");
  e.info("My List", "1.2.3", "https://guide.test/x", {"__Manual", "Game Folder Files"});
  const QSettings ini(e.host.ini, QSettings::IniFormat);
  CHECK(ini.value("Wabbajack/list").toString() == "My List");
  CHECK(ini.value("Wabbajack/game_version").toString() == "1.2.3");
  CHECK(ini.value("Wabbajack/readme").toString() == "https://guide.test/x");
  CHECK(ini.value("Wabbajack/manual_folders").toStringList() ==
        QStringList({"__Manual", "Game Folder Files"}));
  CHECK(e.noticePending());
}

void testNotice()
{
  // nothing pending: nothing shown
  {
    Env e("wjinst-n0");
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("no notice", 0);
  }
  // pending but nothing to tell: no window, and not asked again
  {
    Env e("wjinst-n1");
    e.info("L", "");
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("empty notice", 0);
    CHECK(!e.noticePending());
  }
  // the version the list was made for is the game's (1.2.3 is 1.2.3.0); the list has no name
  {
    Env e("wjinst-n2");
    e.game.ver = "1.2.3.0";
    e.info("", "1.2.3");
    reset();
    g_script = {press("OK")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("same version", 1);
    CHECK(g_seen[0].title == "Before you start The list");
    CHECK(g_seen[0].text.contains("the version you have"));
    CHECK(!e.noticePending());
    // shown once
    Wabbajack::showListNotice(nullptr, e.host);
    expect("once", 1);
  }
  // another version, with a guide; only a web address in a link is opened
  {
    Env e("wjinst-n3");
    e.game.ver = "9.9";
    e.info("Big List", "1.2.3", "https://guide.test/x");
    reset();
    g_script = {[&](QDialog* d) {
      for (QLabel* l : d->findChildren<QLabel*>()) {
        emit l->linkActivated("https://guide.test/x");
        emit l->linkActivated("file:///c:/windows/system32/calc.exe");
        emit l->linkActivated("ftp://guide.test/x");
        emit l->linkActivated("http:///nohost");
        emit l->linkActivated("");
      }
      click(d, "OK");
    }};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("another version", 1);
    CHECK(g_seen[0].title == "Before you start Big List");
    CHECK(g_seen[0].text.contains("<b>9.9</b>"));
    CHECK(g_seen[0].text.contains("The guide:"));
    CHECK(!e.host.opened.empty());
    for (const QUrl& u : e.host.opened) {
      CHECK(u == QUrl("https://guide.test/x"));
    }
  }
  // a guide that isn't a web address is dropped
  {
    Env e("wjinst-n4");
    e.game.ver = "9.9";
    e.info("L", "1.2.3", "file:///c:/x");
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("bad guide", 1);
    CHECK(!g_seen[0].text.contains("The guide:"));
  }
  // the version of the game's exe is what the list names, the plugin says another
  {
    Env e("wjinst-n5");
    const QString exe = e.gameDir + "/game.exe";
    QFile::copy(QStringLiteral("C:/Windows/System32/notepad.exe"), exe);
    const QString fileVersion = MOBase::getFileVersion(exe);
    CHECK(!fileVersion.isEmpty());
    e.game.ver = "1.0";
    e.info("L", fileVersion);
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("exe version", 1);
    CHECK(g_seen[0].text.contains("the version you have"));
  }
  // an exe that has no version, and a version that can't be read (no question, no difference)
  {
    Env e("wjinst-n6");
    write(e.gameDir + "/game.exe", "not an exe");
    e.game.ver = "1.0";
    e.info("L", "2.0");
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("exe without version", 1);
    CHECK(g_seen[0].text.contains("<b>1.0</b>"));
  }
  {
    Env e("wjinst-n7");
    e.game.ver = "beta";
    e.info("L", "2.0");
    reset();
    Wabbajack::showListNotice(nullptr, e.host);
    expect("unreadable version", 1);
    CHECK(g_seen[0].text.contains("the version you have"));
  }
  // the manual folders: the window offers the steps, which open their own window
  {
    Env e("wjinst-n8");
    e.game.ver = "1.0";
    e.folder("__Files Requiring Manual Install", {"a.txt"});
    e.finish();
    e.info("L", "1.0", "https://guide.test/x", {"__Files Requiring Manual Install"});
    reset();
    g_script = {press("Manual steps…"), press("Close")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("manual steps", 2);
    CHECK(g_seen[0].text.contains("<b>"));
    CHECK(g_seen[0].text.contains("install by hand"));
    CHECK(g_seen[1].name == "WabbajackManualStepsDialog");
  }
  // the same, answered OK: no steps
  {
    Env e("wjinst-n9");
    e.folder("__Files Requiring Manual Install", {"a.txt"});
    e.info("L", "", {}, {"__Files Requiring Manual Install"});
    reset();
    g_script = {press("OK")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("manual steps declined", 1);
  }
  // no game: the manual steps have nothing to copy into and end at once
  {
    Env e("wjinst-n10");
    e.host.game = nullptr;
    e.info("L", "1.0", {}, {"__Files Requiring Manual Install"});
    reset();
    g_script = {press("Manual steps…")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("no game", 1);
    CHECK(!g_seen[0].text.contains("version"));
  }
}

// the files a script extender's runtime shows
void activeMod(Env& e, const QString& name, const QStringList& dlls)
{
  const QString path = e.mods + "/" + name;
  for (const QString& f : dlls) {
    write(path + "/Root/" + f);
  }
  QDir().mkpath(path);
  e.host.active.emplace_back(name, path, int(e.host.active.size()));
}

void testConfirm()
{
  const QFileInfo outside("C:/elsewhere/tool.exe");
  // no game, or a program that isn't the game's: no question
  {
    Env e("wjinst-c0");
    e.host.game = nullptr;
    reset();
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, QFileInfo(e.gameDir + "/game.exe")));
    e.host.game = &e.game;
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, outside));
    // inside the mods folder but not a Root folder
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, QFileInfo(e.mods + "/m/tool.exe")));
    // the game says no version
    e.game.ver = "";
    e.info("L", "1.0");
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, QFileInfo(e.gameDir + "/game.exe")));
    expect("no question", 0);
  }
  // the list's own version
  {
    Env e("wjinst-c1");
    e.game.ver = "2.0";
    e.info("Big", "1.0", "https://guide.test/x");
    const QFileInfo exe(e.gameDir + "/game.exe");
    reset();
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, exe));
    expect("cancel", 1);
    CHECK(g_seen[0].name == "WabbajackGameVersionDialog");
    CHECK(g_seen[0].text.contains("Big was made for version 1.0"));
    CHECK(g_seen[0].text.contains("The guide:"));
    // started anyway: not asked again
    g_script = {press("Start anyway")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, exe));
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, exe));
    expect("start anyway", 2);
    // the game is the list's version
    e.game.ver = "1.0";
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, exe));
    expect("same", 2);
  }
  // a program in a mod's Root folder is asked about too; a list with no name
  {
    Env e("wjinst-c2");
    e.game.ver = "2.0";
    e.info("", "1.0");
    reset();
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host,
                                         QFileInfo(e.mods + "/m/Root/loader.exe")));
    expect("root", 1);
    CHECK(g_seen[0].text.contains("The list was made for version 1.0"));
  }
  // a list that doesn't say its version: its script extender's
  {
    Env e("wjinst-c3");
    e.game.ver = "1.10.984";
    const QFileInfo exe(e.gameDir + "/game.exe");
    // no list name: nothing to compare
    e.info("", "");
    activeMod(e, "ext", {"f4se_1_10_163.dll"});
    reset();
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, exe));
    expect("nameless", 0);
    // no active mods
    Env e2("wjinst-c3b");
    e2.game.ver = "1.10.984";
    e2.info("Horizon", "");
    CHECK(Wabbajack::confirmGameVersion(nullptr, e2.host, QFileInfo(e2.gameDir + "/game.exe")));
    // two runtimes: none is the one
    activeMod(e2, "a", {"f4se_1_10_163.dll", "F4SE_1_10_984.DLL", "other.dll"});
    CHECK(Wabbajack::confirmGameVersion(nullptr, e2.host, QFileInfo(e2.gameDir + "/game.exe")));
    // the runtime is the game's
    Env e3("wjinst-c3c");
    e3.game.ver = "1.10.163";
    e3.info("Horizon", "");
    activeMod(e3, "a", {"f4se_1_10_163.dll"});
    CHECK(Wabbajack::confirmGameVersion(nullptr, e3.host, QFileInfo(e3.gameDir + "/game.exe")));
    // a game version with fewer numbers than the runtime's
    e3.game.ver = "1";
    CHECK(Wabbajack::confirmGameVersion(nullptr, e3.host, QFileInfo(e3.gameDir + "/game.exe")));
    expect("same runtime", 0);
    // another one: asked, with the guide
    Env e4("wjinst-c3d");
    e4.game.ver = "1.10.984";
    e4.info("Horizon", "", "https://guide.test/h");
    activeMod(e4, "a", {"f4se_1_10_163.dll"});
    const QFileInfo exe4(e4.gameDir + "/game.exe");
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e4.host, exe4));
    expect("runtime cancel", 1);
    CHECK(g_seen[0].text.contains("script extender is for version 1.10.163"));
    CHECK(g_seen[0].text.contains("The guide:"));
    g_script = {press("Start anyway")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e4.host, exe4));
    CHECK(Wabbajack::confirmGameVersion(nullptr, e4.host, exe4));
    expect("runtime anyway", 2);
    // without a guide
    Env e5("wjinst-c3e");
    e5.game.ver = "1.10.984";
    e5.info("Horizon", "");
    activeMod(e5, "a", {"sksevr_1_4_15.dll"});
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e5.host, QFileInfo(e5.gameDir + "/game.exe")));
    expect("runtime without guide", 3);
    CHECK(!g_seen[2].text.contains("The guide:"));
  }
}

void testSteps()
{
  // hasManualSteps
  {
    Env e("wjinst-s0");
    CHECK(!Wabbajack::hasManualSteps(e.host));
    e.finish();
    CHECK(!Wabbajack::hasManualSteps(e.host));
    e.folder("Game Folder Files", {"x.txt"});
    CHECK(Wabbajack::hasManualSteps(e.host));
  }
  // no game: nothing is shown
  {
    Env e("wjinst-s1");
    e.host.game = nullptr;
    reset();
    Wabbajack::showManualSteps(nullptr, e.host);
    expect("no game", 0);
  }
  // nothing is left
  {
    Env e("wjinst-s2");
    e.info("", "", "https://guide.test/x");
    reset();
    g_script = {press("Close")};
    Wabbajack::showManualSteps(nullptr, e.host);
    expect("nothing left", 1);
    CHECK(g_seen[0].title == "Manual steps of The list");
    CHECK(g_seen[0].text.contains("Nothing is left to do by hand."));
    CHECK(g_seen[0].text.contains("The guide:"));
  }
  // a folder for the game's folder, and a folder of tools
  {
    Env e("wjinst-s3");
    e.info("Fallout List", "1.0");
    e.folder("__Files Requiring Manual Install",
             {"nvse_loader.exe", "Patcher.exe", "bsarch.exe", "xdelta3.exe", "7z.exe", "readme.txt",
              "Read Me.md", "notes.html", "a.txt", "b.txt", "c.txt", "Data/x.esp", "src/a.cpp",
              "debug.pdb", "sub/inner.exe", "Other.exe"});
    e.folder("__Geck Patcher", {"GECK.exe", "FNVpatch.exe", "Decompress.exe", "readme.txt"});
    e.folder("__Empty", {});
    QDir().mkpath(e.base + "/__Empty");
    e.finish();
    e.host.startResult = false;
    reset();
    g_script = {[&](QDialog* d) {
      // a patcher that isn't there yet
      click(d, "Run Patcher.exe…");
      CHECK(allText(d).contains("Copy the files into the game folder first: Patcher.exe"));
      click(d, "Open readme.txt");
      click(d, "Open the folder");
      click(d, "Open the game folder");
      click(d, "Close");
    }};
    Wabbajack::showManualSteps(nullptr, e.host);
    expect("steps", 1);
    CHECK(g_seen[0].text.contains("Files for the game's folder (14 files)"));
    CHECK(g_seen[0].text.contains("and 8 more"));
    CHECK(g_seen[0].text.contains("The guide has you run Other.exe, Patcher.exe in"));
    CHECK(g_seen[0].text.contains("Tools or choices the guide talks about (4 files)"));
    CHECK(g_seen[0].text.contains("Tools &gt; Wabbajack") ||
          g_seen[0].text.contains("Tools > Wabbajack"));
    CHECK(e.host.opened.size() == 1 && e.host.opened[0].isLocalFile());
    // the list's folder, then the game's
    CHECK(e.host.explored.size() == 2 &&
          e.host.explored[1] == e.host.game->gameDirectory().absolutePath());
    CHECK(e.host.started.empty());
  }
  // copying into the game's folder: new files, then the same ones (nothing to do)
  {
    Env e("wjinst-s4");
    e.info("L", "1.0");
    e.folder("Game Folder Files", {"a.txt", "Data/b.txt", "Patcher.exe"});
    e.finish();
    // one file of the game is another one: it is backed up
    write(e.gameDir + "/a.txt", "the game's own");
    // one is the same already
    write(e.gameDir + "/Data/b.txt", "list Data/b.txt");
    reset();
    g_script = {[&](QDialog* d) {
      click(d, "Copy into the game folder");
      CHECK(allText(d).contains("2 files copied into the game folder."));
      CHECK(allText(d).contains("The files they replaced are in"));
      CHECK(!button(d, "Copy into the game folder")->isEnabled());
      // the patcher is there now; it is asked about, and not run
      click(d, "Run Patcher.exe…");
      click(d, "Close");
    },
                [](QDialog* d) { click(d, "Cancel"); }};
    Wabbajack::showManualSteps(nullptr, e.host);
    expect("copy", 2);
    CHECK(g_seen[1].name == "WabbajackRunPatcherDialog");
    CHECK(g_seen[1].title == "Run Patcher.exe?");
    CHECK(read(e.gameDir + "/a.txt") == "list a.txt");
    CHECK(QFileInfo::exists(e.gameDir + "/Patcher.exe"));
    CHECK(e.host.started.empty());
    bool backedUp = false;
    QDirIterator it(Wabbajack::installStateFolder(e.base) + "/game-backup", {"a.txt"},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      backedUp = read(it.next()) == "the game's own";
    }
    CHECK(backedUp);
    // again: everything is there
    g_script = {[](QDialog* d) {
                  click(d, "Copy into the game folder");
                  CHECK(allText(d).contains("Already in the game folder."));
                  click(d, "Run Patcher.exe…");
                  click(d, "Close");
                },
                press("Run")};
    Wabbajack::showManualSteps(nullptr, e.host);
    CHECK(e.host.started.size() == 1);
    CHECK(QDir::fromNativeSeparators(e.host.started[0].second) ==
          QDir::fromNativeSeparators(e.gameDir));
    // and a patcher that doesn't start
    e.host.startResult = false;
    g_script = {[](QDialog* d) {
                  click(d, "Run Patcher.exe…");
                  CHECK(allText(d).contains("Patcher.exe couldn't be started."));
                  click(d, "Close");
                },
                press("Run")};
    Wabbajack::showManualSteps(nullptr, e.host);
    CHECK(e.host.started.size() == 2);
  }
  // a patcher of a folder of its own runs there
  {
    Env e("wjinst-s5");
    e.info("L", "1.0");
    e.folder("__Geck Patcher", {"FNVpatch.exe"});
    e.finish();
    reset();
    g_script = {[](QDialog* d) {
                  click(d, "Run FNVpatch.exe…");
                  click(d, "Close");
                },
                press("Run")};
    Wabbajack::showManualSteps(nullptr, e.host);
    CHECK(e.host.started.size() == 1);
    CHECK(e.host.started[0].first.endsWith("__Geck Patcher/FNVpatch.exe"));
  }
}

// only new files: nothing is backed up
void testFreshCopy()
{
  Env e("wjinst-s6");
  e.info("L", "1.0");
  e.folder("Manual Game Files", {"only.txt"});
  e.finish();
  QString status;
  reset();
  g_script = {[&](QDialog* d) {
    click(d, "Copy into the game folder");
    status = allText(d);
    click(d, "Close");
  }};
  Wabbajack::showManualSteps(nullptr, e.host);
  CHECK(status.contains("1 files copied into the game folder."));
  CHECK(!status.contains("replaced"));
  CHECK(read(e.gameDir + "/only.txt") == "list only.txt");
}

// what can go wrong while copying into the game's folder
void testCopyFailures()
{
  auto setup = [](Env& e, const QStringList& files) {
    e.info("L", "1.0");
    e.folder("Game Folder Files", files);
    e.finish();
  };
  auto copyAndRead = [](Env& e) {
    QString status;
    reset();
    g_script = {[&](QDialog* d) {
      click(d, "Copy into the game folder");
      status = allText(d);
      click(d, "Close");
    }};
    Wabbajack::showManualSteps(nullptr, e.host);
    return status;
  };
  // the game's folder can't be written to
  {
    Env e("wjinst-f0");
    setup(e, {"a.txt"});
    QDir(e.gameDir).removeRecursively();
    write(e.root + "/game", "a file where the folder goes");
    e.game.directory = e.root + "/game";
    const QString status = copyAndRead(e);
    CHECK(status.contains("doesn't let MO2 write in the game folder"));
  }
  // a file of the game that is open and can't be replaced
  {
    Env e("wjinst-f1");
    setup(e, {"a.txt"});
    write(e.gameDir + "/a.txt", "the game's own");
    Hold hold(e.gameDir + "/a.txt");
    CHECK(hold.ok());
    CHECK(copyAndRead(e).contains("is in use and can't be replaced"));
  }
  // the backup can't be made: nothing is copied
  {
    Env e("wjinst-f2");
    setup(e, {"a.txt", "b.txt"});
    write(e.gameDir + "/a.txt", "the game's own");
    write(Wabbajack::installStateFolder(e.base) + "/game-backup", "a file");
    CHECK(copyAndRead(e).contains("couldn't be backed up, so nothing was copied."));
    CHECK(!QFileInfo::exists(e.gameDir + "/b.txt"));
    CHECK(read(e.gameDir + "/a.txt") == "the game's own");
  }
  // the copy of the second file fails: the first one is put back
  {
    Env e("wjinst-f3");
    setup(e, {"a.txt", "b.txt", "c.txt"});
    write(e.gameDir + "/a.txt", "the game's own a");
    write(e.gameDir + "/c.txt", "the game's own c");
    // c.txt can be opened to be read and written but not deleted
    Hold hold(e.gameDir + "/c.txt", FILE_SHARE_READ | FILE_SHARE_WRITE);
    CHECK(hold.ok());
    const QString status = copyAndRead(e);
    CHECK(status.contains("couldn't be copied into the game folder; the files already copied"));
    CHECK(read(e.gameDir + "/a.txt") == "the game's own a");
    CHECK(!QFileInfo::exists(e.gameDir + "/b.txt"));
    CHECK(!QFileInfo::exists(e.gameDir + "/c.txt.mo2new"));
  }
  // the staged copy can't be made (a folder is in its place)
  {
    Env e("wjinst-f4");
    setup(e, {"a.txt"});
    QDir().mkpath(e.gameDir + "/a.txt.mo2new/inner");
    write(e.gameDir + "/a.txt.mo2new/inner/f");
    CHECK(copyAndRead(e).contains("couldn't be copied into the game folder"));
  }
  // the staged file is taken by another program before the rename: an old file comes back, a
  // new one isn't made
  for (const bool existing : {true, false}) {
    for (int attempt = 0; attempt < 5; ++attempt) {
      Env e(existing ? "wjinst-f5" : "wjinst-f6");
      setup(e, {"a.txt"});
      if (existing) {
        write(e.gameDir + "/a.txt", "the game's own");
      }
      QString status;
      {
        Grabber grabber(e.gameDir + "/a.txt.mo2new");
        status = copyAndRead(e);
      }
      if (status.contains("couldn't be copied into the game folder")) {
        CHECK(!existing || read(e.gameDir + "/a.txt") == "the game's own");
        CHECK(existing || !QFileInfo::exists(e.gameDir + "/a.txt"));
        break;
      }
      if (attempt == 4) {
        std::printf("the grabber never won the race (existing: %d)\n", existing);
        CHECK(false);
      }
    }
  }
}

// ---- the files of the manual steps for the game's folder: what is missing, the copy on the
// first opening, the question before a start and the notification

const QString GameFiles = "__Files Requiring Manual Install";

// a Skyrim list's folder: the script extender, its readme, scripts, a config file and its
// sources
void skyrimList(Env& e, bool copy = false)
{
  e.folder(GameFiles, {"skse64_loader.exe", "skse64_1_6_1170.dll", "skse64_readme.txt",
                       "skse64_whatsnew.txt", "Data/Scripts/a.pex", "Data/Scripts/b.pex",
                       "Data/SKSE/skse.ini", "src/skse/main.cpp"});
  e.finish();
  Wabbajack::InstanceInfo info{"Skyrim List", "", "https://guide.test/s", {GameFiles}};
  info.copyGameFiles = copy;
  Wabbajack::writeInstanceInfo(e.host.ini, info);
}

// the game's folder as the user had it: the loader and the DLL already there
void extenderInPlace(Env& e)
{
  write(e.gameDir + "/skse64_loader.exe", "list skse64_loader.exe");
  write(e.gameDir + "/skse64_1_6_1170.dll", "list skse64_1_6_1170.dll");
}

QVariant iniValue(Env& e, const QString& key)
{
  return QSettings(e.host.ini, QSettings::IniFormat).value(key);
}

QCheckBox* checkBox(QDialog* d, const QString& text)
{
  for (QCheckBox* b : d->findChildren<QCheckBox*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  std::printf("no check box '%s' in %s\n", qPrintable(text), qPrintable(d->objectName()));
  CHECK(false);
  return nullptr;
}

const QString StopAsking = "Don't ask again for this instance";
const QString KeepBox    = "Keep these versions of the programs and DLLs: don't ask about them "
                           "again (a different version asks again)";
const QString WarnBox    = "Warn me before starting the game while these files are missing";
const QString RemindBox  = "Show a notification in the main window while they are missing";

void testGameFilesState()
{
  // the real case: loader and DLL in place, the scripts missing; readmes, sources and the
  // config file left out of the warning
  {
    Env e("wjinst-g0");
    skyrimList(e);
    extenderInPlace(e);
    write(e.gameDir + "/Data/SKSE/skse.ini", "the user's own settings");
    const auto state = Wabbajack::gameFilesState(e.host);
    CHECK(state.listed == 5);
    CHECK(state.missing == QStringList({"Data/Scripts/a.pex", "Data/Scripts/b.pex"}));
    CHECK(state.different.isEmpty());
    CHECK(state.pending());
    // a DLL that isn't the list's (another SKSE build): different, even with the scripts there
    Sleep(30);  // a file changed later than the hash kept of it
    write(e.gameDir + "/Data/Scripts/a.pex", "list Data/Scripts/a.pex");
    write(e.gameDir + "/Data/Scripts/b.pex", "another build of b");
    write(e.gameDir + "/skse64_1_6_1170.dll", "list skse64_1_6_1170.dlX");
    const auto other = Wabbajack::gameFilesState(e.host);
    CHECK(other.missing.isEmpty());
    CHECK(other.different == QStringList{"skse64_1_6_1170.dll"});
    // the same again (the hash is kept; a change of the file is seen)
    Sleep(30);
    write(e.gameDir + "/skse64_1_6_1170.dll", "list skse64_1_6_1170.dll");
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
  }
  // an install that didn't finish, a folder that's gone, no game, no game folder: nothing
  {
    Env e("wjinst-g1");
    e.folder(GameFiles, {"x.dll"});
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
    e.finish();
    CHECK(Wabbajack::gameFilesState(e.host).pending());
    e.game.directory = e.root + "/no game here";
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
    e.game.directory = e.gameDir;
    QDir(e.base + "/" + GameFiles).removeRecursively();
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
    e.host.game = nullptr;
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
  }
  // a folder of tools isn't for the game's folder
  {
    Env e("wjinst-g2");
    e.folder("__Geck Patcher", {"GECK.exe"});
    e.finish();
    CHECK(Wabbajack::gameFilesState(e.host).listed == 0);
  }
}

void testAutoCopy()
{
  // partial: the loader and the DLL already there, the scripts and the missing readmes
  // copied; nothing is run
  {
    Env e("wjinst-a0");
    skyrimList(e);
    extenderInPlace(e);
    const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
    CHECK(result.error.isEmpty() && result.replaced.isEmpty());
    CHECK(result.copied.size() == 5);
    CHECK(result.copied.contains("Data/Scripts/b.pex"));
    CHECK(!result.copied.contains("skse64_loader.exe"));
    CHECK(read(e.gameDir + "/Data/Scripts/a.pex") == "list Data/Scripts/a.pex");
    CHECK(QFileInfo::exists(e.gameDir + "/skse64_readme.txt"));
    CHECK(!QFileInfo::exists(e.gameDir + "/src"));
    CHECK(e.host.started.empty());
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
    // again: nothing to copy
    CHECK(Wabbajack::copyGameFilesIfSafe(e.host).copied.isEmpty());
  }
  // a file there that isn't the list's (a config file too): nothing copied, the user decides;
  // a readme that differs doesn't count and isn't replaced
  for (const QString& file : {QString("Data/SKSE/skse.ini"), QString("skse64_loader.exe")}) {
    Env e(file.endsWith(".ini") ? "wjinst-a1" : "wjinst-a1b");
    skyrimList(e);
    write(e.gameDir + "/" + file, "the user's own");
    write(e.gameDir + "/skse64_readme.txt", "an older readme");
    const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
    CHECK(result.replaced == QStringList{file});
    CHECK(result.copied.isEmpty());
    CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));
    CHECK(read(e.gameDir + "/" + file) == "the user's own");
  }
  {
    Env e("wjinst-a2");
    skyrimList(e);
    write(e.gameDir + "/skse64_readme.txt", "an older readme");
    const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
    CHECK(result.replaced.isEmpty() && result.error.isEmpty());
    CHECK(read(e.gameDir + "/skse64_readme.txt") == "an older readme");
  }
  // the copy fails (the game's folder can't be written): nothing copied, said why
  {
    Env e("wjinst-a3");
    skyrimList(e);
    QDir(e.gameDir).removeRecursively();
    write(e.root + "/game", "a file where the folder goes");
    const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
    CHECK(result.error.contains("doesn't let MO2 write in the game folder"));
    CHECK(result.copied.isEmpty());
  }
  // not finished, or no game: nothing
  {
    Env e("wjinst-a4");
    e.folder(GameFiles, {"x.dll"});
    CHECK(Wabbajack::copyGameFilesIfSafe(e.host).copied.isEmpty());
    e.finish();
    e.host.game = nullptr;
    CHECK(Wabbajack::copyGameFilesIfSafe(e.host).copied.isEmpty());
  }
}

// a junction (a folder that is a link) in the list's game files, to a folder outside the
// install: what is behind it is never listed or copied into the game's folder
void testJunctionInGameFiles()
{
  Env e("wjinst-j0");
  skyrimList(e);
  extenderInPlace(e);
  const QString outside = e.root + "/outside";
  write(outside + "/secret.dll", "not the list's");
  const QString link = e.base + "/" + GameFiles + "/Data/j";
  QProcess::execute("cmd.exe", {"/c", "mklink", "/J", QDir::toNativeSeparators(link),
                                QDir::toNativeSeparators(outside)});
  CHECK(QFileInfo(link).isJunction());

  const auto state = Wabbajack::gameFilesState(e.host);
  CHECK(state.listed == 5);
  CHECK(!state.missing.join(u'|').contains("secret"));
  const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
  CHECK(result.error.isEmpty());
  CHECK(result.copied.size() == 5);
  CHECK(!result.copied.join(u'|').contains("secret"));
  CHECK(!QFileInfo::exists(e.gameDir + "/Data/j/secret.dll"));
  CHECK(QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));

  // the link only goes, never what it points to
  QDir().rmdir(link);
  CHECK(QFileInfo::exists(outside + "/secret.dll"));
}

// a program of the game's folder running: found, and nothing is copied while it runs
void testGameRunning()
{
  Env e("wjinst-r0");
  skyrimList(e);
  const QString exe = e.gameDir + "/ping.exe";
  CHECK(QFile::copy("C:/Windows/System32/PING.EXE", exe));
  CHECK(Wabbajack::programRunningIn(e.gameDir).isEmpty());
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + QDir::toNativeSeparators(exe).toStdWString() + L"\" -n 60 127.0.0.1";
  const bool started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                      CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != FALSE;
  CHECK(started);
  if (!started) {
    return;
  }
  CHECK(Wabbajack::programRunningIn(e.gameDir).compare("ping.exe", Qt::CaseInsensitive) == 0);
  CHECK(Wabbajack::programRunningIn(e.root + "/elsewhere").isEmpty());
  const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
  CHECK(result.error.contains("is running from the game folder"));
  CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));
  TerminateProcess(pi.hProcess, 0);
  WaitForSingleObject(pi.hProcess, 5000);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
}

void testLaunchQuestion()
{
  const auto loader = [](Env& e) {
    return QFileInfo(e.gameDir + "/skse64_loader.exe");
  };
  // a program that isn't the game's, an instance without the files, or nothing missing:
  // no question
  {
    Env e("wjinst-l0");
    reset();
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    skyrimList(e);
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, QFileInfo("C:/elsewhere/tool.exe")));
    // only the config file differs
    Wabbajack::copyGameFilesIfSafe(e.host);
    extenderInPlace(e);
    Wabbajack::copyGameFilesIfSafe(e.host);
    write(e.gameDir + "/Data/SKSE/skse.ini", "the user's own settings");
    write(e.gameDir + "/skse64_readme.txt", "another readme");
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("no question", 0);
  }
  // missing scripts: Cancel ends the start (a box ticked then Cancel changes nothing); Start
  // anyway is for that start only
  {
    Env e("wjinst-l1");
    skyrimList(e);
    extenderInPlace(e);
    reset();
    g_script = {[](QDialog* d) {
      checkBox(d, StopAsking)->setChecked(true);
      click(d, "Cancel");
    }};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("cancel", 1);
    CHECK(g_seen[0].name == "WabbajackMissingFilesDialog");
    CHECK(g_seen[0].title == "Files of Skyrim List's manual steps aren't in the game folder");
    CHECK(g_seen[0].text.contains("3 files the list leaves for the game's folder aren't there"));
    CHECK(g_seen[0].text.contains("Data\\Scripts\\a.pex"));
    CHECK(g_seen[0].text.contains("turns the question back on"));
    CHECK(iniValue(e, "Wabbajack/warn_missing_game_files").isNull());
    g_script = {press("Start anyway")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("asked each start", 3);
    // a loader in a mod's Root folder is asked about too
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host,
                                         QFileInfo(e.mods + "/SKSE/Root/skse64_loader.exe")));
    expect("root", 4);
    // Copy now: copied, started, not asked again; nothing of the list is run
    g_script = {press("Copy now")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    CHECK(read(e.gameDir + "/Data/Scripts/b.pex") == "list Data/Scripts/b.pex");
    CHECK(e.host.started.empty());
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("copied", 5);
  }
  // by keyboard (a run from the command line waits on this question): the focus starts on
  // Cancel, the safe answer (Copy now replaces files in the game folder, Start anyway may start
  // the game without the list's extender), Esc cancels, and both ways on have an access key
  {
    Env e("wjinst-lk");
    skyrimList(e);
    extenderInPlace(e);
    reset();
    g_script = {[](QDialog* d) {
      QPushButton* copy   = button(d, "Copy now");
      QPushButton* start  = button(d, "Start anyway");
      QPushButton* cancel = button(d, "Cancel");
      CHECK(copy != nullptr && start != nullptr && cancel != nullptr);
      if (copy == nullptr || start == nullptr || cancel == nullptr) {
        return;
      }
      CHECK(d->focusWidget() == cancel);
      CHECK(start->shortcut() == QKeySequence(Qt::ALT | Qt::Key_S));
      CHECK(copy->shortcut() == QKeySequence(Qt::ALT | Qt::Key_C));
      start->click();
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("keyboard", 1);
  }
  // a DLL that isn't the list's: Copy now replaces it, backed up
  {
    Env e("wjinst-l2");
    skyrimList(e);
    Wabbajack::copyGameFilesIfSafe(e.host);
    Wabbajack::copyGameFilesIfSafe(e.host);
    write(e.gameDir + "/skse64_1_6_1170.dll", "an older build");
    write(e.gameDir + "/Data/SKSE/skse.ini", "the user's own settings");
    reset();
    g_script = {press("Copy now")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("different", 1);
    CHECK(g_seen[0].text.contains("1 programs or DLLs in the game's folder aren't the list's"));
    CHECK(read(e.gameDir + "/skse64_1_6_1170.dll") == "list skse64_1_6_1170.dll");
    // the user's config file stays
    CHECK(read(e.gameDir + "/Data/SKSE/skse.ini") == "the user's own settings");
    bool backedUp = false;
    QDirIterator it(Wabbajack::installStateFolder(e.base) + "/game-backup",
                    {"skse64_1_6_1170.dll"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      backedUp = read(it.next()) == "an older build";
    }
    CHECK(backedUp);
  }
  // a DLL the user updated (another SKSE build), as in an instance of beta 18: kept with its
  // box and Start anyway, not asked about again while it stays the same; another build asks
  // again; a file missing still asks; the instance's own box still turns it all off
  {
    Env e("wjinst-l6");
    skyrimList(e);
    Wabbajack::copyGameFilesIfSafe(e.host);
    write(e.gameDir + "/skse64_1_6_1170.dll", "the user's newer build");
    reset();
    // ticked, then Cancel: nothing kept
    g_script = {[](QDialog* d) {
      CHECK(checkBox(d, StopAsking + ", about any file") != nullptr);
      checkBox(d, KeepBox)->setChecked(true);
      click(d, "Cancel");
    }};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    CHECK(iniValue(e, "Wabbajack/accepted_game_files").isNull());
    // Start anyway without the box: nothing kept either
    g_script = {press("Start anyway")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    CHECK(iniValue(e, "Wabbajack/accepted_game_files").isNull());
    g_script = {[](QDialog* d) {
      checkBox(d, KeepBox)->setChecked(true);
      click(d, "Start anyway");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    CHECK(iniValue(e, "Wabbajack/warn_missing_game_files").isNull());
    CHECK(iniValue(e, "Wabbajack/accepted_game_files").toStringList().size() == 1);
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("kept", 3);
    CHECK(!Wabbajack::gameFilesState(e.host).pending());
    CHECK(Wabbajack::manualFilesReminder(e.host) == 0);
    CHECK(read(e.gameDir + "/skse64_1_6_1170.dll") == "the user's newer build");
    // another build: asked again; kept again, it takes the old one's place
    Sleep(30);
    write(e.gameDir + "/skse64_1_6_1170.dll", "an even newer build of it");
    g_script = {[](QDialog* d) {
      checkBox(d, KeepBox)->setChecked(true);
      click(d, "Start anyway");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("another build", 4);
    CHECK(g_seen[3].text.contains("skse64_1_6_1170.dll"));
    CHECK(iniValue(e, "Wabbajack/accepted_game_files").toStringList().size() == 1);
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("kept again", 4);
    // a script of the list gone: asked, about it alone, with the instance's box only
    QFile::remove(e.gameDir + "/Data/Scripts/a.pex");
    g_script = {[](QDialog* d) {
      for (QCheckBox* b : d->findChildren<QCheckBox*>()) {
        CHECK(b->text() != KeepBox);
      }
      checkBox(d, StopAsking)->setChecked(true);
      click(d, "Start anyway");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("missing", 5);
    CHECK(g_seen[4].text.contains("Data\\Scripts\\a.pex"));
    CHECK(!g_seen[4].text.contains("aren't the list's"));
    // the instance's box: no more questions, about any file
    CHECK(iniValue(e, "Wabbajack/warn_missing_game_files").toBool() == false);
    Sleep(30);
    write(e.gameDir + "/skse64_1_6_1170.dll", "yet another build of the extender");
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("off", 5);
  }
  // the box ticked: no button copies over the files it keeps, Copy now copies only the
  // others. Also by Enter on the box (the real dialog presses nothing there, see
  // askFirst; this stand-in keeps Copy now as the default, so here Enter reaches it)
  for (const bool enter : {false, true}) {
    Env e(enter ? "wjinst-l7b" : "wjinst-l7");
    skyrimList(e);
    Wabbajack::copyGameFilesIfSafe(e.host);
    write(e.gameDir + "/skse64_1_6_1170.dll", "the user's newer build");
    QFile::remove(e.gameDir + "/Data/Scripts/a.pex");
    reset();
    g_script = {[enter](QDialog* d) {
      QCheckBox* box = checkBox(d, KeepBox);
      box->setChecked(true);
      if (!enter) {
        click(d, "Copy now");
        return;
      }
      box->setFocus();
      QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QApplication::sendEvent(box, &press);
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("kept with Copy now", 1);
    CHECK(read(e.gameDir + "/skse64_1_6_1170.dll") == "the user's newer build");
    CHECK(read(e.gameDir + "/Data/Scripts/a.pex") == "list Data/Scripts/a.pex");
    CHECK(iniValue(e, "Wabbajack/accepted_game_files").toStringList().size() == 1);
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("not asked again", 1);
  }
  // the copy fails (the game is running): said, then Cancel or Start anyway
  {
    Env e("wjinst-l3");
    skyrimList(e);
    reset();
    const QString exe = e.gameDir + "/ping.exe";
    QFile::copy("C:/Windows/System32/PING.EXE", exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + QDir::toNativeSeparators(exe).toStdWString() + L"\" -n 60 127.0.0.1";
    CHECK(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                         nullptr, &si, &pi) != FALSE);
    // asked the same way by keyboard: the focus on Cancel, an access key to start
    g_script = {press("Copy now"), [](QDialog* d) {
                  QPushButton* start  = button(d, "Start anyway");
                  QPushButton* cancel = button(d, "Cancel");
                  CHECK(start != nullptr && cancel != nullptr);
                  if (start == nullptr || cancel == nullptr) {
                    return;
                  }
                  CHECK(d->focusWidget() == cancel);
                  CHECK(start->shortcut() == QKeySequence(Qt::ALT | Qt::Key_S));
                  cancel->click();
                }};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    g_script = {press("Copy now"), press("Start anyway")};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("copy failed", 4);
    CHECK(g_seen[1].name == "WabbajackCopyFailedDialog");
    CHECK(g_seen[1].text.contains("is running from the game folder"));
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  // stop asking: only with the box ticked and Start anyway; the manual steps turn it back on,
  // the notification stays meanwhile
  {
    Env e("wjinst-l4");
    skyrimList(e);
    reset();
    g_script = {[](QDialog* d) {
      checkBox(d, StopAsking)->setChecked(true);
      click(d, "Start anyway");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    CHECK(iniValue(e, "Wabbajack/warn_missing_game_files").toBool() == false);
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("stopped", 1);
    CHECK(Wabbajack::manualFilesReminder(e.host) == 5);
    g_script = {[](QDialog* d) {
      CHECK(!checkBox(d, WarnBox)->isChecked());
      CHECK(checkBox(d, RemindBox)->isChecked());
      checkBox(d, WarnBox)->setChecked(true);
      click(d, "Close");
    }};
    Wabbajack::showManualSteps(nullptr, e.host);
    g_script = {press("Cancel")};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("asked again", 3);
  }
  // two folders for the game, the second fails: the first one's files are put
  // back too, as the message says
  {
    Env e("wjinst-l5");
    e.info("L", "1.0");
    e.folder("Game Folder Files", {"Data/Scripts/a.pex"});
    e.folder("Manual Game Files", {"Data/Scripts/b.pex", "c.dll"});
    e.finish();
    write(e.gameDir + "/c.dll", "an older build");
    // c.dll can be opened to be read and written but not deleted
    Hold hold(e.gameDir + "/c.dll", FILE_SHARE_READ | FILE_SHARE_WRITE);
    CHECK(hold.ok());
    reset();
    QString status;
    g_script = {press("Copy now"), [&](QDialog* d) {
                  status = allText(d);
                  click(d, "Cancel");
                }};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host, loader(e)));
    expect("second folder failed", 2);
    CHECK(status.contains("the files already copied were put back"));
    CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));
    CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/b.pex"));
    CHECK(read(e.gameDir + "/c.dll") == "an older build");
  }
}

void testReminder()
{
  Env e("wjinst-m0");
  // no list, or not finished: nothing
  CHECK(Wabbajack::manualFilesReminder(e.host) == 0);
  skyrimList(e);
  extenderInPlace(e);
  CHECK(Wabbajack::manualFilesReminder(e.host) == 3);
  const QString text = Wabbajack::manualFilesDescription(e.host);
  CHECK(text.contains("Skyrim List was installed from a Wabbajack list"));
  CHECK(text.contains("Data\\Scripts\\a.pex"));
  CHECK(text.contains("Fix it opens the list's manual steps"));
  // turned off in the manual steps (copied in another way on purpose), and back on
  reset();
  g_script = {[](QDialog* d) {
    checkBox(d, RemindBox)->setChecked(false);
    click(d, "Close");
  }};
  Wabbajack::showManualSteps(nullptr, e.host);
  CHECK(Wabbajack::manualFilesReminder(e.host) == 0);
  g_script = {[](QDialog* d) {
    checkBox(d, RemindBox)->setChecked(true);
    // the copy from the window ends it
    click(d, "Copy into the game folder");
    click(d, "Close");
  }};
  Wabbajack::showManualSteps(nullptr, e.host);
  CHECK(Wabbajack::manualFilesReminder(e.host) == 0);
  CHECK(iniValue(e, "Wabbajack/remind_missing_game_files").toBool());
}

void testFirstOpening()
{
  // the install's copy: done, said in the notice; the steps don't open (nothing left)
  {
    Env e("wjinst-o0");
    skyrimList(e, true);
    extenderInPlace(e);
    CHECK(iniValue(e, "Wabbajack/copy_game_files").toBool());
    reset();
    g_script = {press("OK")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("copied notice", 1);
    CHECK(g_seen[0].name == "WabbajackListNoticeDialog");
    CHECK(g_seen[0].text.contains("MO2 Revamped copied 5 files"));
    CHECK(read(e.gameDir + "/Data/Scripts/a.pex") == "list Data/Scripts/a.pex");
    CHECK(iniValue(e, "Wabbajack/copy_game_files").isNull());
    CHECK(!e.noticePending());
    CHECK(e.host.started.empty());
  }
  // a file would be replaced: nothing copied, the manual steps open by themselves (one
  // window), saying why
  {
    Env e("wjinst-o1");
    skyrimList(e, true);
    write(e.gameDir + "/skse64_loader.exe", "another loader");
    reset();
    g_script = {press("Close")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("held back", 1);
    CHECK(g_seen[0].name == "WabbajackManualStepsDialog");
    CHECK(g_seen[0].text.contains("didn't copy"));
    CHECK(g_seen[0].text.contains("skse64_loader.exe"));
    CHECK(g_seen[0].text.contains("opens again from Tools"));
    CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));
    // once
    Wabbajack::showListNotice(nullptr, e.host);
    expect("once", 1);
  }
  // the box unticked (or an instance from before): no copy, the steps open while files are
  // missing, with the game's version on top
  {
    Env e("wjinst-o2");
    skyrimList(e);
    e.game.ver = "1.6.1170";
    Wabbajack::writeInstanceInfo(e.host.ini, {"Skyrim List", "1.6.1170", "", {GameFiles}});
    reset();
    g_script = {press("Close")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("pending", 1);
    CHECK(g_seen[0].name == "WabbajackManualStepsDialog");
    CHECK(g_seen[0].text.contains("the version you have"));
    CHECK(!QFileInfo::exists(e.gameDir + "/Data/Scripts/a.pex"));
  }
  // already in place, no box: the notice says so
  {
    Env e("wjinst-o3");
    skyrimList(e);
    Wabbajack::copyGameFilesIfSafe(e.host);
    reset();
    g_script = {press("OK")};
    Wabbajack::showListNotice(nullptr, e.host);
    expect("in place", 1);
    CHECK(g_seen[0].text.contains("are already there"));
  }
}

// a second folder for the game's folder, one of tools, and the odd cases of the question's
// and the notice's copy
void testSeveralFolders()
{
  // a text file deeper in the files that names itself a document is one: never listed
  {
    Env e("wjinst-s0");
    e.folder(GameFiles, {"x.dll", "Data/Mod/ReadMe first.txt", "Data/Mod/Credits.txt",
                         "Data/Mod/settings.txt"});
    e.finish();
    const auto state = Wabbajack::gameFilesState(e.host);
    CHECK(state.listed == 2);
    CHECK(state.missing == QStringList({"Data/Mod/settings.txt", "x.dll"}));
  }
  // the first folder is copied, the second fails: the first one's files are put back, a
  // replaced one from its backup; the folder of tools and one with nothing to copy are
  // passed over
  {
    Env e("wjinst-s1");
    e.folder("Game Folder Files", {"a.dll", "new.dll"});
    e.folder("Manual Game Files", {"same.dll"});
    e.folder("__Files Requiring Manual Install", {"skse64_loader.exe"});
    e.folder("__A Patcher", {"GECK.exe"});
    e.finish();
    write(e.gameDir + "/a.dll", "the game's own a");
    write(e.gameDir + "/same.dll", "list same.dll");
    QDir().mkpath(e.gameDir + "/skse64_loader.exe.mo2new/inner");
    write(e.gameDir + "/skse64_loader.exe.mo2new/inner/f");
    reset();
    g_script = {press("Copy now"), [](QDialog* d) {
                  CHECK(d->objectName() == "WabbajackCopyFailedDialog");
                  click(d, "Cancel");
                }};
    CHECK(!Wabbajack::confirmGameVersion(nullptr, e.host,
                                         QFileInfo(e.gameDir + "/skse64_loader.exe")));
    expect("rolled back", 2);
    CHECK(read(e.gameDir + "/a.dll") == "the game's own a");
    CHECK(!QFileInfo::exists(e.gameDir + "/new.dll"));
    CHECK(!QFileInfo::exists(e.gameDir + "/GECK.exe"));
    // the copy at the first opening passes the tools over too
    QDir(e.gameDir + "/skse64_loader.exe.mo2new").removeRecursively();
    QFile::remove(e.gameDir + "/a.dll");
    const auto result = Wabbajack::copyGameFilesIfSafe(e.host);
    CHECK(result.error.isEmpty() && result.copied.size() == 3);
    CHECK(!QFileInfo::exists(e.gameDir + "/GECK.exe"));
  }
  // two folders bring their own version of a file the game has (copied the same second):
  // the second doesn't fail on the backup the first made, which keeps the game's own one
  {
    Env e("wjinst-s3");
    e.folder("Game Folder Files", {"skse64_loader.exe"});
    e.folder(GameFiles, {"skse64_loader.exe"});
    write(e.base + "/" + GameFiles + "/skse64_loader.exe", "the manual one");
    e.finish();
    write(e.gameDir + "/skse64_loader.exe", "an older build");
    reset();
    g_script = {press("Copy now"), [](QDialog* d) {
                  CHECK(d->objectName() != "WabbajackCopyFailedDialog");
                  click(d, "Cancel");
                }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host,
                                        QFileInfo(e.gameDir + "/skse64_loader.exe")));
    expect("two versions", 1);
    CHECK(read(e.gameDir + "/skse64_loader.exe") != "an older build");
    QList<QByteArray> backups;
    QDirIterator it(Wabbajack::installStateFolder(e.base) + "/game-backup",
                    {"skse64_loader.exe"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      backups << read(it.next());
    }
    CHECK(backups.contains("an older build"));
  }
  // "Keep these versions" with a file that can't be read any more: nothing is kept for it,
  // so it is asked about again
  {
    Env e("wjinst-s2");
    e.folder(GameFiles, {"skse64_loader.exe"});
    e.finish();
    write(e.gameDir + "/skse64_loader.exe", "an older build");
    const QFileInfo loader(e.gameDir + "/skse64_loader.exe");
    std::unique_ptr<Hold> hold;
    reset();
    g_script = {[&](QDialog* d) {
      Sleep(30);
      write(e.gameDir + "/skse64_loader.exe", "changed while the question was up");
      hold = std::make_unique<Hold>(e.gameDir + "/skse64_loader.exe");
      CHECK(hold->ok());
      checkBox(d, KeepBox)->setChecked(true);
      click(d, "Start anyway");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host, loader));
    hold.reset();
    CHECK(QSettings(e.host.ini, QSettings::IniFormat)
              .value("Wabbajack/accepted_game_files")
              .toStringList()
              .isEmpty());
    Sleep(30);
    write(e.gameDir + "/skse64_loader.exe", "changed once more");
    CHECK(Wabbajack::gameFilesState(e.host).different == QStringList{"skse64_loader.exe"});
  }
  // the game gone while the question is up: nothing to copy, the start goes on
  {
    Env e("wjinst-s3");
    e.folder(GameFiles, {"skse64_loader.exe"});
    e.finish();
    reset();
    g_script = {[&](QDialog* d) {
      e.host.game = nullptr;
      click(d, "Copy now");
    }};
    CHECK(Wabbajack::confirmGameVersion(nullptr, e.host,
                                        QFileInfo(e.gameDir + "/skse64_loader.exe")));
    expect("game gone", 1);
    CHECK(!QFileInfo::exists(e.gameDir + "/skse64_loader.exe"));
  }
  // the first opening's copy fails: said, and the manual steps open
  {
    Env e("wjinst-s4");
    skyrimList(e, true);
    QDir(e.gameDir).removeRecursively();
    write(e.root + "/game", "a file where the folder goes");
    reset();
    g_script = {press("Close")};
    Wabbajack::showListNotice(nullptr, e.host);
    CHECK(!g_seen.empty() && g_seen[0].text.contains("couldn't be copied: "));
  }
}

// ---- the processes Windows lists, as the test says (the exe's own imports)

void* patchImport(const char* function, void* with)
{
  const auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
  const auto dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
  const auto nt   = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  for (auto* i = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
       i->Name != 0; ++i) {
    auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + i->OriginalFirstThunk);
    auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + i->FirstThunk);
    for (; name->u1.AddressOfData != 0; ++name, ++slot) {
      if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) ||
          std::strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)
                          ->Name,
                      function) != 0) {
        continue;
      }
      void* was = reinterpret_cast<void*>(slot->u1.Function);
      DWORD protect = 0;
      VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protect);
      slot->u1.Function = reinterpret_cast<ULONG_PTR>(with);
      VirtualProtect(slot, sizeof(*slot), protect, &protect);
      return was;
    }
  }
  return nullptr;
}

HANDLE WINAPI noSnapshot(DWORD, DWORD)
{
  SetLastError(ERROR_ACCESS_DENIED);
  return INVALID_HANDLE_VALUE;
}

int g_refused = 0;
HANDLE WINAPI noProcess(DWORD, BOOL, DWORD)
{
  ++g_refused;
  SetLastError(ERROR_ACCESS_DENIED);
  return nullptr;
}

// Windows that lists no processes, or lets none be opened: no program is taken as running
void testProcessesUnreadable()
{
  Env e("wjinst-p0");
  void* snapshot = patchImport("CreateToolhelp32Snapshot", &noSnapshot);
  CHECK(snapshot != nullptr);
  CHECK(Wabbajack::programRunningIn(e.gameDir).isEmpty());
  patchImport("CreateToolhelp32Snapshot", snapshot);
  void* open = patchImport("OpenProcess", &noProcess);
  CHECK(open != nullptr);
  CHECK(Wabbajack::programRunningIn(e.gameDir).isEmpty());
  CHECK(g_refused > 0);
  patchImport("OpenProcess", open);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  // a scenario that hangs ends the run
  std::thread([] {
    Sleep(240000);
    std::printf("TIMEOUT\n");
    std::fflush(stdout);
    std::_Exit(3);
  }).detach();
  QTimer ticker;
  QObject::connect(&ticker, &QTimer::timeout, &answerTick);
  ticker.start(10);

  testInfo();
  std::printf("info\n");
  testNotice();
  std::printf("notice\n");
  testConfirm();
  std::printf("confirm\n");
  testSteps();
  testFreshCopy();
  std::printf("steps\n");
  testCopyFailures();
  std::printf("copy failures\n");
  testGameFilesState();
  testAutoCopy();
  testJunctionInGameFiles();
  testGameRunning();
  std::printf("game files\n");
  testLaunchQuestion();
  std::printf("launch question\n");
  testReminder();
  testFirstOpening();
  std::printf("first opening\n");
  testSeveralFolders();
  testProcessesUnreadable();
  std::printf("several folders, processes\n");
  return kit::finish("wabbajackinstance_test");
}

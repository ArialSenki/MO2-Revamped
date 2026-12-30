// MO2 Revamped: tests of the main window (not shipped). mainwindow.cpp is part of this
// translation unit, so the helpers in its unnamed namespace are reached as they are; the
// rest of the program is the stand-ins of mainwindow_fakes.h (force-included), over the
// real form, settings, profile, mods and Fluent pieces. Everything is written under the
// temp folder (the global settings beside a program folder of the test's own); the shell
// and the browser are stood in for. MO2R_MW_ONLY=smoke,listingOwner runs some sections.
//
// The real organizercore.h brings the settings in; the stand-in doesn't (settings.h
// undefines Windows' "interface", which env's sources need), so they come first here
#include "settings.h"

// the Recycle Bin of the window's own deletes (the profile's backups): deleted for good
// in the test's folders, never sent to the real bin. The names in recycleRefused stay
namespace mw
{
inline QStringList recycleRefused;
}
MOShared::ShellRemoveResult testRecycle(const QStringList& paths, bool recycle, QWidget*)
{
  MOShared::ShellRemoveResult result;
  for (const QString& path : paths) {
    const QString name = QFileInfo(path).fileName();
    mw::note(QString("recycle %1 %2").arg(name).arg(recycle));
    if (mw::recycleRefused.contains(name) || !QFile::remove(path)) {
      result.remaining << path;
    }
  }
  return result;
}
#define shellRemove testRecycle
// the tests may run elevated: whether the process is, as the window asks it (drag and
// drop's line in the log); -1: Windows' own answer
namespace mw
{
inline int elevation = -1;
}
BOOL testTokenInformation(HANDLE token, TOKEN_INFORMATION_CLASS asked, LPVOID info,
                          DWORD size, PDWORD needed)
{
  if (mw::elevation >= 0 && asked == TokenElevation && size >= sizeof(TOKEN_ELEVATION)) {
    static_cast<TOKEN_ELEVATION*>(info)->TokenIsElevated = mw::elevation;
    *needed = sizeof(TOKEN_ELEVATION);
    return TRUE;
  }
  return ::GetTokenInformation(token, asked, info, size, needed);
}
#define GetTokenInformation testTokenInformation
#include "mainwindow.cpp"
#undef GetTokenInformation
#undef shellRemove

#include "../shell_seam.h"
#include "profilehost.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "bsawriter.h"
#include <bsafile.h>
#include <bsafolder.h>
#include <dataarchives.h>
#include <filehash.h>
#include <gameplugins.h>
#include <localsavegames.h>

#include <QCommandLinkButton>
#include <QDesktopServices>
#include <QMimeData>
#include <QProcess>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QStatusTipEvent>
#include <QTest>
#include <QWheelEvent>

#include <cstring>
#include <thread>
#include <tuple>

// ---- stand-ins for the free functions of the rest of the program the window calls (in
// this file: defined once). Each notes its call; what it answers is in mw::

namespace mw
{
inline bool exitAnswer = false;
inline bool exiting = false, canCloseNow = false;
inline QString chosenDirectory;
// whether the shell starts what it is asked to (nothing is started either way)
inline bool shellStarts = true;
}  // namespace mw

bool ExitModOrganizer(ExitFlags e)
{
  mw::note(QString("exit %1").arg(e.toInt()));
  return mw::exitAnswer;
}
bool ModOrganizerExiting()
{
  return mw::exiting;
}
bool ModOrganizerCanCloseNow()
{
  return mw::canCloseNow;
}
void setExceptionHandlers() {}
void setStartupDiagnosticPhase(const char*) noexcept {}
void writeStartupDiagnosticEvent(const char* event) noexcept
{
  mw::note(QString("startup %1").arg(event));
}

namespace QuickUi
{
// the Qt Quick pieces are off in the tests: the Widgets windows ask
bool enabled()
{
  return false;
}
bool chooseTheme(QWidget*, const QString&, const QString&, const QString&, const QString&,
                 const QVariantList&, int, std::optional<int>&)
{
  return false;
}
}  // namespace QuickUi

void FileDialogMemory::restore(const Settings&)
{
  mw::note("file dialogs restored");
}
QString FileDialogMemory::getExistingDirectory(const QString& dirID, QWidget*, const QString&,
                                               const QString&, QFileDialog::Options)
{
  mw::note("ask directory " + dirID);
  return mw::chosenDirectory;
}

namespace
{
QString g_root;

// a crash says where, in the test's log (the test runs where no debugger is)
LONG WINAPI reportCrash(EXCEPTION_POINTERS* info)
{
  std::printf("FAIL crashed: exception 0x%08lx at %p\n", info->ExceptionRecord->ExceptionCode,
              info->ExceptionRecord->ExceptionAddress);
  HANDLE process = ::GetCurrentProcess();
  ::SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
  ::SymInitialize(process, nullptr, TRUE);
  CONTEXT context = *info->ContextRecord;
  STACKFRAME64 frame{};
  frame.AddrPC.Offset    = context.Rip;
  frame.AddrPC.Mode      = AddrModeFlat;
  frame.AddrFrame.Offset = context.Rbp;
  frame.AddrFrame.Mode   = AddrModeFlat;
  frame.AddrStack.Offset = context.Rsp;
  frame.AddrStack.Mode   = AddrModeFlat;
  for (int i = 0; i < 40 && ::StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, ::GetCurrentThread(),
                                           &frame, &context, nullptr, SymFunctionTableAccess64,
                                           SymGetModuleBase64, nullptr);
       ++i) {
    char buffer[sizeof(SYMBOL_INFO) + 256]{};
    auto* symbol         = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen   = 255;
    DWORD64 offset       = 0;
    IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD lineOffset  = 0;
    const bool named  = ::SymFromAddr(process, frame.AddrPC.Offset, &offset, symbol);
    const bool lined  = ::SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineOffset, &line);
    std::printf("  %s %s:%lu\n", named ? symbol->Name : "?", lined ? line.FileName : "",
                lined ? line.LineNumber : 0);
  }
  std::printf("mainwindow_test: %d passed, %d failed\n", kit::passed, kit::failed + 1);
  std::fflush(stdout);
  return EXCEPTION_EXECUTE_HANDLER;
}

// ---- what profiles ask of the windows and the shell

class Host : public IProfileHost
{
public:
  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList& paths) override
  {
    MOShared::ShellRemoveResult r;
    r.remaining = paths;
    return r;
  }
  void showIniRestoredNotice(const QString&, const QString&) override {}
};
Host g_profileHost;
}  // namespace

IProfileHost& profileHost()
{
  return g_profileHost;
}

namespace
{

// ---- the game

class Game : public uitest::FakeGame
{
public:
  QString m_dir, m_documents, m_shortName = "SkyrimSE", m_support;
  QString m_display = "Skyrim Special Edition";
  QStringList m_inis, m_primary, m_valid;
  QList<MOBase::ExecutableInfo> m_executables;
  QIcon m_icon;
  QString m_nexus = "skyrimspecialedition";
  // where the saves are, when not in the documents' "saves" folder
  QString m_saves;
  SortMechanism m_sort = SortMechanism::NONE;
  Game() : FakeGame("Skyrim Special Edition") {}
  SortMechanism sortMechanism() const override { return m_sort; }
  QString gameName() const override { return "Skyrim Special Edition"; }
  QString displayGameName() const override { return m_display; }
  QStringList primarySources() const override { return m_primary; }
  QStringList validShortNames() const override { return m_valid; }
  QList<MOBase::ExecutableInfo> executables() const override { return m_executables; }
  QIcon gameIcon() const override { return m_icon; }
  QString name() const override { return gameName(); }
  QString gameShortName() const override { return m_shortName; }
  QString getSupportURL() const override { return m_support; }
  QStringList iniFiles() const override { return m_inis; }
  QString gameNexusName() const override { return m_nexus; }
  QDir gameDirectory() const override { return QDir(m_dir); }
  QString m_data = "/Data";
  QDir dataDirectory() const override { return QDir(m_dir + m_data); }
  QDir documentsDirectory() const override { return QDir(m_documents); }
  QDir savesDirectory() const override
  {
    return QDir(m_saves.isEmpty() ? m_documents + "/saves" : m_saves);
  }
  QString binaryName() const override { return "SkyrimSE.exe"; }
};

// ---- an instance with its settings, profile, core and (once opened) the main window

struct World
{
  QString root, instance;
  Game game;
  PluginContainer plugins;
  std::unique_ptr<Settings> settings;
  std::unique_ptr<OrganizerCore> core;
  std::unique_ptr<Profile> profile;
  std::unique_ptr<MainWindow> window;

  explicit World(const QString& name)
  {
    mw::calls.clear();
    root     = g_root + "/" + name;
    instance = root + "/instance";
    for (const QString& d : {instance + "/mods", instance + "/profiles/Default",
                             instance + "/overwrite", instance + "/downloads",
                             root + "/game/Data", root + "/documents/saves"}) {
      QDir().mkpath(d);
    }
    kit::write(root + "/game/SkyrimSE.exe");
    game.m_dir       = root + "/game";
    game.m_documents = root + "/documents";
    plugins.games    = {&game};

    openSettings();
    settings->paths().setBase(instance);
    settings->setArchiveParsing(false);
    // the first start's questions are a later section's
    settings->setFirstStart(false);
    GlobalSettings::setHideCategoryReminder(true);
    profile = std::make_unique<Profile>(QDir(instance + "/profiles/Default"), &game,
                                        plugins.gameFeatures());
    openCore();
    mw::instanceGame = &game;
  }

  void openSettings()
  {
    settings = std::make_unique<Settings>(instance + "/ModOrganizer.ini", true);
    settings->game().setPlugin(&game);
  }

  void openCore()
  {
    core          = std::make_unique<OrganizerCore>(*settings, plugins);
    core->game    = &game;
    core->profile = profile.get();
  }

  // MO2 closed and started again: the window and the core go, the settings are read
  // from the file again. The programs are the core's, so they are kept
  void restart()
  {
    window.reset();
    const ExecutablesList programs = core->executables;
    core.reset();
    settings.reset();
    openSettings();
    openCore();
    core->executables = programs;
  }

  MainWindow& open()
  {
    window = std::make_unique<MainWindow>(*settings, *core, plugins);
    return *window;
  }

  ~World()
  {
    window.reset();
    core.reset();
    profile.reset();
    settings.reset();
    ModInfo::clear();
  }
};

// runs `f` on the next modal dialog, then closes it if `f` left it open
class OnDialog : public QObject
{
public:
  explicit OnDialog(std::function<void(QDialog*)> f) : m_f(std::move(f))
  {
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (d == nullptr || !m_f) {
        return;
      }
      auto f = std::exchange(m_f, nullptr);
      ++seen;
      f(d);
      if (d->isVisible() && QApplication::activeModalWidget() == d) {
        d->reject();
      }
    });
    m_timer.start(15);
  }
  int seen = 0;

private:
  std::function<void(QDialog*)> m_f;
  QTimer m_timer;
};

QAbstractButton* buttonWithText(QWidget* w, const QString& text)
{
  for (auto* b : w->findChildren<QAbstractButton*>()) {
    if (b->text().contains(text, Qt::CaseInsensitive)) {
      return b;
    }
  }
  return nullptr;
}

void waitFor(const std::function<bool()>& done, int ms = 2000)
{
  QElapsedTimer t;
  t.start();
  while (!done() && t.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
}

// =============================================================================
// the window as a whole: built over the stand-ins, shown and taken apart

void smoke()
{
  World w("smoke");
  MainWindow& win = w.open();
  CHECK(mw::called("ui set"));
  CHECK(w.core->ui == &win);
  CHECK(win.mainWindow() == &win);
  win.show();
  QTest::qWait(50);
  CHECK(win.isVisible());
  // the log's expander row is the dock's title bar
  CHECK(win.findChild<QWidget*>("logDockTitleBar") != nullptr);
  // the nxm:// links are registered through the helper, in the shell
  waitFor([] { return mw::count("shell ") > 0; }, 1500);
  CHECK(mw::count("shell ") == 1 && mw::calls.filter("shell ").front().endsWith("nxmhandler.exe"));
  w.window.reset();
  CHECK(mw::called("ui cleared"));
  CHECK(w.core->ui == nullptr);
}

// =============================================================================
// the helpers at the top of mainwindow.cpp

void toolbarSizes()
{
  // the Windows 11 sizes stay
  CHECK(toolbarIconSize({16, 16}) == QSize(16, 16));
  CHECK(toolbarIconSize({20, 20}) == QSize(20, 20));
  CHECK(toolbarIconSize({28, 28}) == QSize(28, 28));
  // the sizes of older versions map to them
  CHECK(toolbarIconSize(SmallToolbarSize) == QSize(16, 16));
  CHECK(toolbarIconSize({12, 12}) == QSize(16, 16));
  CHECK(toolbarIconSize(MediumToolbarSize) == QSize(20, 20));
  CHECK(toolbarIconSize({30, 25}) == QSize(20, 20));
  CHECK(toolbarIconSize(LargeToolbarSize) == QSize(28, 28));
  CHECK(toolbarIconSize({64, 64}) == QSize(28, 28));
  CHECK(UnmanagedModName() == "Base game");
  CHECK(!makeEndorsementMenuIcon(":/MO/gui/mainwindow/endorse.svg").isNull() ||
        makeEndorsementMenuIcon(":/missing").isNull());
}

void webEngineHelper()
{
  const QString helper = QCoreApplication::applicationDirPath() + "/dlls/QtWebEngineProcess.exe";
  const QString native = QDir::toNativeSeparators(helper);
  qunsetenv("QTWEBENGINEPROCESS_PATH");
  // no helper beside the program: nothing is set
  QFile::remove(helper);
  {
    WebEngineProcessPath path;
    CHECK(!qEnvironmentVariableIsSet("QTWEBENGINEPROCESS_PATH"));
  }
  // the helper in dlls/: set while the web engine starts, gone afterwards
  kit::write(helper);
  {
    WebEngineProcessPath path;
    CHECK(qEnvironmentVariable("QTWEBENGINEPROCESS_PATH") == native);
  }
  CHECK(qEnvironmentVariable("QTWEBENGINEPROCESS_PATH").isEmpty());
  // the user's own setting is left alone
  qputenv("QTWEBENGINEPROCESS_PATH", "C:/elsewhere/helper.exe");
  {
    WebEngineProcessPath path;
    CHECK(qEnvironmentVariable("QTWEBENGINEPROCESS_PATH") == "C:/elsewhere/helper.exe");
  }
  CHECK(qEnvironmentVariable("QTWEBENGINEPROCESS_PATH") == "C:/elsewhere/helper.exe");
  qunsetenv("QTWEBENGINEPROCESS_PATH");
  QDir(QCoreApplication::applicationDirPath() + "/dlls").removeRecursively();
}

// ---- who uploaded the MO2 Revamped page

APIUserAccount account(const QString& id, const QString& name)
{
  return APIUserAccount().apiKey("key-" + id).id(id).name(name);
}

void forgetListing()
{
  GlobalSettings::remove(OwnListingUser);
  GlobalSettings::remove(OwnListingIsOwn);
  GlobalSettings::remove(OwnListingChecked);
  s_ownerCheckRequest = -1;
}

QVariantMap listingAnswer(const QString& memberId, const QString& uploadedBy,
                          const QString& status = {})
{
  QVariantMap mod{{"user", QVariantMap{{"member_id", memberId}}},
                  {"uploaded_by", uploadedBy}};
  if (!status.isEmpty()) {
    mod["endorsement"] = QVariantMap{{"endorse_status", status}};
  }
  return mod;
}

void listingOwner()
{
  World w("listing");
  auto& nexus = NexusInterface::instance();
  forgetListing();
  QObject context;
  int changes = 0;
  const auto changed = [&] { ++changes; };

  // nobody signed in, or Nexus never asked
  nexus.user = APIUserAccount();
  CHECK(!ownsRevampedListing());
  checkListingOwner(APIUserAccount(), &context, changed);
  checkListingOwner(APIUserAccount().apiKey("k"), &context, changed);
  CHECK(mw::count("nexus api") == 0);

  // the endorsement integration is off: no request
  w.settings->nexus().setEndorsementIntegration(false);
  checkListingOwner(account("1", "Author"), &context, changed);
  CHECK(mw::count("nexus api") == 0);
  w.settings->nexus().setEndorsementIntegration(true);

  // asked, and the answer for another request is not this one
  checkListingOwner(account("1", "Author"), &context, changed);
  CHECK(mw::count("nexus api /v1/games/") == 1);
  CHECK(s_ownerCheckRequest > 0);
  const int first = s_ownerCheckRequest;
  // one at a time
  checkListingOwner(account("1", "Author"), &context, changed);
  CHECK(mw::count("nexus api") == 1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("1", "Author"), first + 100);
  CHECK(changes == 0);
  CHECK(s_ownerCheckRequest == first);

  // the uploader's member id is this account's: its own page, and what it decided
  w.settings->nexus().setEndorsementState(EndorsementState::NoDecision);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("1", "someone", "Endorsed"), first);
  CHECK(changes == 1);
  CHECK(s_ownerCheckRequest == -1);
  CHECK(GlobalSettings::value(OwnListingUser).toString() == "1");
  CHECK(GlobalSettings::value(OwnListingIsOwn).toBool());
  CHECK(w.settings->nexus().endorsementState() == EndorsementState::Accepted);
  nexus.user = account("1", "Author");
  CHECK(ownsRevampedListing());
  // answered once: a second answer with that id does nothing
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("1", "x"), first);
  CHECK(changes == 1);

  // checked within a day: not asked again
  mw::calls.clear();
  checkListingOwner(account("1", "Author"), &context, changed);
  CHECK(mw::count("nexus api") == 0);

  // another account: asked; the uploader's name matches, whatever its case
  checkListingOwner(account("2", "Second"), &context, changed);
  CHECK(mw::count("nexus api") == 1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("9", "SECOND"), s_ownerCheckRequest);
  CHECK(changes == 2);
  CHECK(GlobalSettings::value(OwnListingUser).toString() == "2");
  CHECK(GlobalSettings::value(OwnListingIsOwn).toBool());
  // that account signed in isn't the one kept: not its own page
  CHECK(!ownsRevampedListing());

  // a day later, someone else's page; no decision in the answer leaves the state alone
  GlobalSettings::setValue(OwnListingChecked, QDateTime::currentDateTimeUtc().addDays(-2));
  mw::calls.clear();
  checkListingOwner(account("2", "Second"), &context, changed);
  CHECK(mw::count("nexus api") == 1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("9", "Author"), s_ownerCheckRequest);
  CHECK(changes == 3);
  CHECK(!GlobalSettings::value(OwnListingIsOwn).toBool());
  CHECK(w.settings->nexus().endorsementState() == EndorsementState::Accepted);
  nexus.user = account("2", "Second");
  CHECK(!ownsRevampedListing());

  // the request couldn't be sent: nothing waits for an answer
  forgetListing();
  nexus.sendRequests = false;
  checkListingOwner(account("3", "Third"), &context, changed);
  nexus.sendRequests = true;
  CHECK(s_ownerCheckRequest == -1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("3", "Third"), -1);
  CHECK(changes == 3);
  CHECK(GlobalSettings::value(OwnListingUser).toString().isEmpty());

  // the context goes: so does what waited for the answer
  {
    QObject gone;
    checkListingOwner(account("4", "Fourth"), &gone, changed);
  }
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("4", "Fourth"), s_ownerCheckRequest);
  CHECK(changes == 3);
  forgetListing();
  nexus.user = APIUserAccount();
}

// the check fails at Nexus, then another account signs in: its answer is kept for it
void listingOwnerAfterFailure()
{
  World w("listing-failure");
  auto& nexus = NexusInterface::instance();
  forgetListing();
  MainWindow& win = w.open();

  emit nexus.access.credentialsReceived(account("1", "First"));
  const int failed = s_ownerCheckRequest;
  CHECK(failed > 0);
  CHECK(QMetaObject::invokeMethod(&win, "nxmRequestFailed", Qt::DirectConnection,
                                  Q_ARG(QString, QString()), Q_ARG(int, 0), Q_ARG(int, 0),
                                  Q_ARG(QVariant, QVariant()), Q_ARG(int, failed),
                                  Q_ARG(int, 500), Q_ARG(QString, "server error")));
  CHECK(s_ownerCheckRequest == -1);

  emit nexus.access.credentialsReceived(account("2", "Second"));
  const int second = s_ownerCheckRequest;
  CHECK(second > failed);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("2", "Second"), second);
  CHECK(s_ownerCheckRequest == -1);
  CHECK(GlobalSettings::value(OwnListingUser).toString() == "2");
  CHECK(GlobalSettings::value(OwnListingIsOwn).toBool());
  nexus.user = account("2", "Second");
  CHECK(ownsRevampedListing());

  // and nothing is left waiting: a later answer with no check in flight changes nothing
  GlobalSettings::setValue(OwnListingUser, "kept");
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("2", "Second"), -1);
  CHECK(GlobalSettings::value(OwnListingUser).toString() == "kept");
  forgetListing();

  // the window that waited for an answer goes (MO2 restarts in the same process): the
  // next window asks again
  {
    QObject gone;
    checkListingOwner(account("3", "Third"), &gone, [] {});
  }
  CHECK(s_ownerCheckRequest > 0);
  mw::calls.clear();
  int changes = 0;
  QObject next;
  checkListingOwner(account("3", "Third"), &next, [&] { ++changes; });
  CHECK(mw::count("nexus api") == 1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("3", "Third"), s_ownerCheckRequest);
  CHECK(changes == 1);
  CHECK(GlobalSettings::value(OwnListingUser).toString() == "3");
  forgetListing();
  nexus.user = APIUserAccount();
}

// =============================================================================
// the log's expander row

// Windows' own record of where a window goes, which the offscreen platform's windows
// don't have: while the object lives it answers with `rect`, and keeps what it is given
struct NativePlacement
{
  RECT rect{};
  std::vector<WINDOWPLACEMENT> set;
  ULONG_PTR realGet = 0, realSet = 0;

  static NativePlacement*& current()
  {
    static NativePlacement* p = nullptr;
    return p;
  }
  static BOOL WINAPI get(HWND, WINDOWPLACEMENT* placement)
  {
    placement->rcNormalPosition = current()->rect;
    return TRUE;
  }
  static BOOL WINAPI give(HWND, const WINDOWPLACEMENT* placement)
  {
    current()->set.push_back(*placement);
    return TRUE;
  }
  NativePlacement()
  {
    current() = this;
    shellseam::replaceImport("GetWindowPlacement", &get, realGet, nullptr);
    shellseam::replaceImport("SetWindowPlacement", &give, realSet, nullptr);
  }
  ~NativePlacement()
  {
    shellseam::replaceImport<decltype(&get)>("GetWindowPlacement", nullptr, realGet,
                                             nullptr);
    shellseam::replaceImport<decltype(&give)>("SetWindowPlacement", nullptr, realSet,
                                              nullptr);
    current() = nullptr;
  }
};

struct LogDock
{
  QMainWindow window;
  QDockWidget* dock;
  QWidget* content;
  QTreeView* list;
  LogDockTitleBar* bar;
  std::vector<bool> expanded;

  LogDock()
  {
    LogModel::instance().clear();
    window.setCentralWidget(new QWidget);
    dock    = new QDockWidget(QStringLiteral("Log"), &window);
    content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    list = new QTreeView(content);
    list->setObjectName("logList");
    list->setModel(&LogModel::instance());
    list->setMinimumHeight(140);
    layout->addWidget(list);
    dock->setWidget(content);
    dock->setMinimumHeight(175);
    window.addDockWidget(Qt::BottomDockWidgetArea, dock);
    bar = new LogDockTitleBar(dock);
    bar->expandedChanged = [this](bool e) { expanded.push_back(e); };
    dock->setTitleBarWidget(bar);
    window.resize(900, 700);
    window.show();
    QTest::qWait(30);
  }

  QToolButton* button(const char* name) const { return bar->findChild<QToolButton*>(name); }
  QLabel* label(const char* name) const { return bar->findChild<QLabel*>(name); }
  QString summary() const { return label("logDockSummaryLabel")->text(); }

  void click(QPoint at = {150, 12}, Qt::MouseButton b = Qt::LeftButton, QPoint to = {-1, -1})
  {
    if (to.x() < 0) {
      to = at;
    }
    QMouseEvent press(QEvent::MouseButtonPress, at, bar->mapToGlobal(at), b, b, {});
    QApplication::sendEvent(bar, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, to, bar->mapToGlobal(to), b, {}, {});
    QApplication::sendEvent(bar, &release);
  }

  // until the row's animation has run
  void settle()
  {
    QTest::qWait(20);
    waitFor([this] {
      for (auto* a : bar->findChildren<QVariantAnimation*>()) {
        if (a->state() != QAbstractAnimation::Stopped) {
          return false;
        }
      }
      return true;
    }, 3000);
    QTest::qWait(20);
  }
};

void addLog(const std::string& message)
{
  MOBase::log::Entry e;
  e.time             = std::chrono::system_clock::now();
  e.level            = MOBase::log::Info;
  e.message          = message;
  e.formattedMessage = message;
  LogModel::instance().add(e);
}

void logTitleBar()
{
  LogDock d;
  // docked at the bottom only, and not dragged out by its row
  CHECK(d.dock->allowedAreas() == Qt::BottomDockWidgetArea);
  CHECK(!(d.dock->features() & QDockWidget::DockWidgetMovable));
  CHECK(d.bar->sizeHint() == QSize(180, 34));
  CHECK(d.bar->minimumSizeHint() == QSize(82, 34));
  CHECK(d.bar->isExpanded());
  CHECK(d.bar->expandedHeight() == 175);
  CHECK(d.button("logDockExpandButton")->toolTip() == "Collapse log");
  CHECK(d.button("logDockCloseButton")->toolTip() == "Close log panel");
  CHECK(d.button("logDockFloatButton")->toolTip() == "Float log panel");
  CHECK(d.label("logDockTitleLabel")->text() == "Log");
  CHECK(d.bar->cursor().shape() == Qt::PointingHandCursor);

  // the title follows the dock's
  d.dock->setWindowTitle("Journal");
  CHECK(d.label("logDockTitleLabel")->text() == "Journal");

  // the last line, as written: its first line with text, never markup
  addLog("\n   \n  first <data> line  \nsecond line");
  waitFor([&] { return !d.summary().isEmpty(); });
  CHECK(d.summary() == "first <data> line");
  CHECK(d.label("logDockSummaryLabel")->textFormat() == Qt::PlainText);
  CHECK(d.label("logDockSummaryLabel")->toolTip().contains("&lt;data&gt;"));
  // a very long one is cut before it is measured
  addLog(std::string(2000, 'x'));
  waitFor([&] { return d.summary().startsWith("xx"); });
  CHECK(d.label("logDockSummaryLabel")->toolTip().count('x') == 512);
  // narrow, it is elided
  d.bar->resize(200, 34);
  QTest::qWait(60);
  CHECK(d.summary().endsWith(QChar(0x2026)) || d.summary().isEmpty());
  d.window.resize(900, 700);
  QTest::qWait(30);
  // Clear all
  LogModel::instance().clear();
  CHECK(d.summary().isEmpty());
  CHECK(d.label("logDockSummaryLabel")->toolTip().isEmpty());
  // a font or style change measures it again
  addLog("again");
  waitFor([&] { return d.summary() == "again"; });
  QEvent font(QEvent::FontChange);
  QApplication::sendEvent(d.bar, &font);
  QTest::qWait(80);
  CHECK(d.summary() == "again");

  // the chevron folds and opens the log
  const int dockMinimum = d.dock->minimumHeight();
  d.button("logDockExpandButton")->click();
  CHECK(!d.bar->isExpanded());
  CHECK(d.expanded == std::vector<bool>{false});
  CHECK(d.button("logDockExpandButton")->toolTip() == "Expand log");
  CHECK(d.list->focusPolicy() == Qt::NoFocus);
  CHECK(d.dock->minimumHeight() == 34);
  d.settle();
  // asked again: nothing to do
  d.bar->setExpanded(false);
  CHECK(d.expanded.size() == 1);
  d.button("logDockExpandButton")->click();
  CHECK(d.bar->isExpanded());
  CHECK(d.list->focusPolicy() == Qt::StrongFocus);
  d.settle();
  // opened: the minimums are back
  CHECK(d.dock->minimumHeight() == std::max(dockMinimum, 175));
  CHECK(d.list->minimumHeight() == 140);

  // the whole row is a button: a click folds, a drag or another button doesn't
  d.click();
  CHECK(!d.bar->isExpanded());
  d.settle();
  d.click({150, 12}, Qt::LeftButton, {170, 12});
  CHECK(!d.bar->isExpanded());
  d.click({150, 12}, Qt::RightButton);
  CHECK(!d.bar->isExpanded());
  // a double-click counts as its first click only
  d.click();
  CHECK(d.bar->isExpanded());
  QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(150, 12), d.bar->mapToGlobal(QPointF(150, 12)),
                  Qt::LeftButton, Qt::LeftButton, {});
  QApplication::sendEvent(d.bar, &dbl);
  CHECK(dbl.isAccepted());
  d.click();
  CHECK(d.bar->isExpanded());
  d.click();
  CHECK(!d.bar->isExpanded());
  d.click();
  CHECK(d.bar->isExpanded());
  d.settle();

  // folded again while still opening: it keeps the height it was opening to
  d.bar->setExpanded(false);
  d.settle();
  d.bar->setExpanded(true);
  d.bar->setExpanded(false);
  d.settle();
  CHECK(d.bar->expandedHeight() >= 175);
  d.bar->setExpanded(true);
  d.settle();

  // the language changes: the texts are set again
  d.button("logDockCloseButton")->setToolTip("x");
  QEvent language(QEvent::LanguageChange);
  QApplication::sendEvent(d.bar, &language);
  CHECK(d.button("logDockCloseButton")->toolTip() == "Close log panel");

  // the close button hides the log
  d.button("logDockCloseButton")->click();
  CHECK(d.dock->isHidden());
  d.dock->show();
  QTest::qWait(30);
}

void logFoldAtStart()
{
  // folded as it was left, opening later to the height it had then
  {
    LogDock d;
    d.bar->foldAtStart(320);
    CHECK(!d.bar->isExpanded());
    CHECK(d.bar->expandedHeight() == 320);
    d.settle();
    d.bar->setExpanded(true);
    d.settle();
  }
  // a height no taller than the row: the usual height
  {
    LogDock d;
    const int height = d.dock->height();
    d.bar->foldAtStart(20);
    CHECK(!d.bar->isExpanded());
    CHECK(d.bar->expandedHeight() == std::max(height, 175));
  }
  // closed last time: it folds once it is shown again
  {
    LogDock d;
    d.dock->hide();
    d.bar->foldAtStart(300);
    CHECK(d.bar->isExpanded());
    d.dock->show();
    waitFor([&] { return !d.bar->isExpanded(); });
    CHECK(!d.bar->isExpanded());
    CHECK(d.bar->expandedHeight() == 300);
  }
  // floating: it doesn't fold
  {
    LogDock d;
    d.dock->setFloating(true);
    QTest::qWait(30);
    d.bar->foldAtStart(300);
    CHECK(d.bar->isExpanded());
    d.bar->setExpanded(false);
    CHECK(d.bar->isExpanded());
  }
}

void logFloating()
{
  LogDock d;
  // folded, then floated by its button: open in a window of its own
  d.bar->setExpanded(false);
  d.settle();
  addLog("a line");
  QTest::qWait(80);
  d.button("logDockFloatButton")->click();
  QTest::qWait(30);
  CHECK(d.dock->isFloating());
  CHECK(d.bar->isExpanded());
  CHECK(d.dock->property("fluentFloating").toBool());
  CHECK(d.button("logDockFloatButton")->toolTip() == "Dock log panel");
  CHECK(!d.button("logDockExpandButton")->isVisible());
  CHECK(!d.button("logDockCloseButton")->isVisible());
  CHECK(!d.label("logDockTitleLabel")->isVisible());
  CHECK(d.summary().isEmpty());
  CHECK(d.bar->cursor().shape() == Qt::ArrowCursor);
  // the columns' names instead
  QStringList headings;
  for (auto* l : d.bar->findChildren<QLabel*>("logDockColumnLabel")) {
    if (l->isVisible()) {
      headings << l->text();
    }
  }
  headings.sort();
  CHECK(headings == QStringList({"Message", "Time"}));
  // the list's columns move: the headings follow
  d.list->header()->resizeSection(0, 120);
  d.list->resize(d.list->width() - 10, d.list->height());
  QTest::qWait(30);
  // a click on the row doesn't fold a floating log; a double-click goes to the dock
  d.click();
  CHECK(d.bar->isExpanded());
  QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(150, 12), d.bar->mapToGlobal(QPointF(150, 12)),
                  Qt::LeftButton, Qt::LeftButton, {});
  QApplication::sendEvent(d.bar, &dbl);
  waitFor([&] { return !d.dock->isFloating(); });
  CHECK(!d.dock->isFloating());
  d.settle();
  // it was folded when it floated: folded again
  CHECK(!d.bar->isExpanded());
  d.button("logDockFloatButton")->click();
  QTest::qWait(30);
  CHECK(d.dock->isFloating());
  d.bar->themeChanged();
  CHECK(!d.bar->floatMaximized());
  (void)d.bar->floatPlacement();

  // a log left maximized and floating: the window state goes when it docks
  d.dock->setWindowState(d.dock->windowState() | Qt::WindowMaximized);
  d.button("logDockFloatButton")->click();
  QTest::qWait(60);
  CHECK(!d.dock->isFloating());
  CHECK(!(d.dock->windowState() & Qt::WindowMaximized));
  CHECK(!d.dock->property("fluentFloating").toBool());
  // folded before it floated: folded again
  waitFor([&] { return !d.bar->isExpanded(); });
  CHECK(!d.bar->isExpanded());
  CHECK(d.button("logDockFloatButton")->toolTip() == "Float log panel");
  d.settle();

  // open and floated, then docked: open, at its height
  d.bar->setExpanded(true);
  d.settle();
  d.button("logDockFloatButton")->click();
  QTest::qWait(30);
  d.button("logDockFloatButton")->click();
  QTest::qWait(60);
  CHECK(d.bar->isExpanded());
  d.settle();
  d.bar->themeChanged();

  // floated and docked again before the window settled: what was queued for either finds
  // the other state and leaves it alone
  d.button("logDockFloatButton")->click();
  d.button("logDockFloatButton")->click();
  d.button("logDockFloatButton")->click();
  QTest::qWait(60);
  CHECK(d.dock->isFloating());
  d.button("logDockFloatButton")->click();
  QTest::qWait(60);
  CHECK(!d.dock->isFloating());
  d.settle();
  d.button("logDockFloatButton")->click();
  d.button("logDockFloatButton")->click();
  QTest::qWait(60);
  CHECK(!d.dock->isFloating());
  d.settle();

  // pressed floating, released docked (a double-click that docked it): not a click on the row
  const bool before = d.bar->isExpanded();
  d.button("logDockFloatButton")->click();
  QTest::qWait(30);
  QMouseEvent press(QEvent::MouseButtonPress, QPointF(150, 12), d.bar->mapToGlobal(QPointF(150, 12)),
                    Qt::LeftButton, Qt::LeftButton, {});
  QApplication::sendEvent(d.bar, &press);
  d.dock->setFloating(false);
  QMouseEvent release(QEvent::MouseButtonRelease, QPointF(150, 12),
                      d.bar->mapToGlobal(QPointF(150, 12)), Qt::LeftButton, {}, {});
  QApplication::sendEvent(d.bar, &release);
  QTest::qWait(60);
  d.settle();
  CHECK(d.bar->isExpanded() == before);
}

void logRestoredFloating()
{
  // Qt restores a log that was floating at start, hidden: shown later where it was
  LogDock d;
  d.dock->hide();
  d.dock->setFloating(true);
  QTest::qWait(30);
  CHECK(d.dock->isFloating());
  d.bar->setFloatPlacement("10 20 700 420");
  d.bar->showFloating(false);
  QTest::qWait(60);
  CHECK(d.dock->isVisible());
  // shown maximized when it was left so
  d.bar->showFloating(true);
  QTest::qWait(60);
  CHECK(d.dock->isMaximized() || d.dock->isVisible());
  d.bar->themeChanged();
  // far off the screen: moved back onto it
  d.dock->showNormal();
  d.dock->setGeometry(5000, 5000, 400, 300);
  d.bar->showFloating(false);
  QTest::qWait(60);
  if (d.dock->screen() != nullptr) {
    CHECK(d.dock->screen()->availableGeometry().intersects(d.dock->frameGeometry()));
  }
  // the window itself past the screen's edge: the log opens beside it, then is moved
  // back onto the screen
  d.dock->showNormal();
  d.window.move(4000, 3000);
  d.bar->showFloating(false);
  QTest::qWait(60);
  if (d.dock->screen() != nullptr) {
    CHECK(d.dock->screen()->availableGeometry().contains(d.dock->frameGeometry().center()));
  }
  d.window.move(0, 0);
  // Windows' own place of the floating window: read, and nothing for an empty one
  {
    NativePlacement native;
    native.rect = {-30, 5, 400, 305};
    d.dock->showNormal();
    CHECK(d.bar->floatPlacement() == "-30 5 400 305");
    native.rect = {10, 10, 10, 300};
    CHECK(d.bar->floatPlacement().isEmpty());
    // a place kept that isn't four corners isn't given to Windows
    d.bar->setFloatPlacement("1 2 3");
    d.bar->showFloating(false);
    CHECK(native.set.empty());
    QTest::qWait(60);
  }
  // not floating: nothing to show
  d.dock->setFloating(false);
  QTest::qWait(30);
  d.bar->showFloating(false);
  CHECK(d.bar->floatPlacement().isEmpty());
}

void logControlButtons()
{
  // the float and close glyphs, pressed and not, floating and docked
  QWidget parent;
  LogDockControlButton close(LogDockControlButton::Glyph::Close, &parent);
  LogDockControlButton floater(LogDockControlButton::Glyph::Float, &parent);
  CHECK(close.objectName() == "logDockCloseButton");
  CHECK(floater.objectName() == "logDockFloatButton");
  CHECK(close.size() == QSize(24, 24));
  CHECK(close.focusPolicy() == Qt::TabFocus);
  parent.show();
  // with the keyboard focus: the accent ring
  QApplication::setActiveWindow(&parent);
  close.setFocus(Qt::TabFocusReason);
  CHECK(!close.grab().isNull());
  for (bool down : {false, true}) {
    close.setDown(down);
    floater.setDown(down);
    CHECK(!close.grab().isNull());
    CHECK(!floater.grab().isNull());
    floater.setFloating(true);
    CHECK(!floater.grab().isNull());
    floater.setFloating(true);
    floater.setFloating(false);
  }
}

// =============================================================================
// the columns that share the width of their list

struct Columns
{
  QWidget window;
  QTreeView* view;
  QStandardItemModel model;

  Columns(const QString& name, const QStringList& headers)
  {
    view = new QTreeView(&window);
    view->setObjectName(name);
    model.setHorizontalHeaderLabels(headers);
    model.appendRow(new QStandardItem("row"));
    view->setModel(&model);
    window.resize(1000, 400);
    window.show();
  }

  int total() const
  {
    int sum = 0;
    for (int c = 0; c < model.columnCount(); ++c) {
      if (!view->header()->isSectionHidden(c)) {
        sum += view->header()->sectionSize(c);
      }
    }
    return sum;
  }

  void width(int w)
  {
    view->resize(w, 300);
    QTest::qWait(30);
  }

  void mouse(QEvent::Type type)
  {
    QMouseEvent e(type, QPointF(5, 5), view->header()->mapToGlobal(QPointF(5, 5)),
                  Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                  {});
    QApplication::sendEvent(view->header()->viewport(), &e);
  }
};

void columnSizer()
{
  // the Data tab's tree: the columns fill the width, at least their minimums
  {
    Columns c("dataTree", {"Name", "Mod", "Size", "Date", "Origin"});
    auto* sizer = new ResponsiveColumnSizer(c.view, &c.window);
    (void)sizer;
    CHECK(!c.view->header()->stretchLastSection());
    CHECK(c.view->header()->sectionResizeMode(0) == QHeaderView::Interactive);
    c.width(900);
    CHECK(std::abs(c.total() - c.view->viewport()->width()) <= 1);
    // narrower than the minimums: each keeps its own
    c.width(300);
    CHECK(c.view->header()->sectionSize(0) >= 130);
    CHECK(c.view->header()->sectionSize(4) >= 145);
    CHECK(c.total() > c.view->viewport()->width());
    // a hidden column gets nothing
    c.width(900);
    c.view->header()->hideSection(3);
    c.width(880);
    CHECK(std::abs(c.total() - c.view->viewport()->width()) <= 1);
    c.view->header()->showSection(3);
    // dragging a column edge: the user's widths are kept as the new proportions
    c.mouse(QEvent::MouseButtonPress);
    c.view->header()->resizeSection(0, 400);
    c.width(870);
    CHECK(c.view->header()->sectionSize(0) == 400);
    c.mouse(QEvent::MouseButtonRelease);
    QTest::qWait(30);
    CHECK(std::abs(c.total() - c.view->viewport()->width()) <= 1);
    CHECK(c.view->header()->sectionSize(0) > c.view->header()->sectionSize(1));
    // a release without a press does nothing
    c.mouse(QEvent::MouseButtonRelease);
    // the model gets a column: measured again
    c.model.setHorizontalHeaderLabels({"Name", "Mod", "Size", "Date", "Origin", "Extra"});
    c.width(990);
    CHECK(std::abs(c.total() - c.view->viewport()->width()) <= 1);
  }
  // the downloads scroll sideways only when their minimums don't fit
  {
    Columns c("downloadView", {"Name", "Status", "Size", "Date", "Mod", "Version", "ID", "Game"});
    new ResponsiveColumnSizer(c.view, &c.window);
    c.width(400);
    CHECK(c.view->horizontalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
    c.width(1000);
    QTest::qWait(30);
    CHECK(c.view->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
  }
  // the mod list: the "#" column stays small, the name takes the most
  {
    QStringList headers;
    // and one more than the list has: the caption's minimum
    for (int i = 0; i <= ModList::COL_LASTCOLUMN + 1; ++i) {
      headers << QString("C%1").arg(i);
    }
    headers[ModList::COL_PRIORITY] = "#";
    Columns c("modList", headers);
    for (int i = 0; i <= ModList::COL_LASTCOLUMN; ++i) {
      c.view->header()->resizeSection(i, 100);
    }
    c.view->header()->resizeSection(ModList::COL_NAME, 2);
    for (int i = 3; i <= ModList::COL_LASTCOLUMN; ++i) {
      if (i != ModList::COL_PRIORITY) {
        c.view->header()->hideSection(i);
      }
    }
    new ResponsiveColumnSizer(c.view, &c.window);
    c.width(1200);
    CHECK(c.view->header()->sectionSize(ModList::COL_PRIORITY) == 52);
    CHECK(c.view->header()->sectionSize(ModList::COL_NAME) >
          c.view->header()->sectionSize(ModList::COL_CONFLICTFLAGS));
    // the mod list isn't sized again on every header change, only on its own resize
    c.mouse(QEvent::MouseButtonPress);
    c.mouse(QEvent::MouseButtonRelease);
    QTest::qWait(30);
    c.width(1100);
    CHECK(c.view->header()->sectionSize(ModList::COL_PRIORITY) == 52);
    // the narrowest list keeps the status labels whole
    c.width(200);
    CHECK(c.view->header()->sectionSize(ModList::COL_CONFLICTFLAGS) >=
          FluentStatusDelegate::widestLabel(c.view->font()));
  }
  // the saves and any other list: their minimums, or the caption's
  {
    Columns c("savegameList", {"Save", "Date", "Extra"});
    new ResponsiveColumnSizer(c.view, &c.window);
    c.width(300);
    CHECK(c.view->header()->sectionSize(0) >= 200);
    CHECK(c.view->header()->sectionSize(1) >= 160);
  }
  {
    Columns c("otherList", {"A very long caption for a column", "B"});
    new ResponsiveColumnSizer(c.view, &c.window);
    c.width(120);
    CHECK(c.view->header()->sectionSize(1) >= 72);
    CHECK(c.view->header()->sectionSize(0) > 72);
    // every column hidden: nothing to share
    c.view->header()->hideSection(0);
    c.view->header()->hideSection(1);
    c.width(500);
  }
  // the view goes before the queued sizing runs
  {
    Columns c("dataTree", {"Name", "Mod"});
    new ResponsiveColumnSizer(c.view, &c.window);
    c.view->resize(500, 300);
    delete c.view;
    QTest::qWait(30);
  }
  // no view: nothing happens
  {
    QObject owner;
    auto* sizer = new ResponsiveColumnSizer(nullptr, &owner);
    CHECK(sizer->parent() == &owner);
  }
}

// =============================================================================
// the backup and endorsement prompts

void prompts()
{
  QWidget parent;
  // the endorsement question
  {
    OnDialog on([](QDialog* d) {
      CHECK(d->objectName() == "revampedEndorsementDialog");
      CHECK(d->windowTitle() == "Endorse");
      buttonWithText(d, "Yes, endorse")->click();
    });
    CHECK(askNexusEndorsement(&parent, "Endorse", "Endorse it?", "Why", "Yes, endorse",
                              "Not now"));
    CHECK(on.seen == 1);
  }
  {
    OnDialog on([](QDialog* d) { buttonWithText(d, "Not now")->click(); });
    CHECK(!askNexusEndorsement(&parent, "Endorse", "Endorse it?", "Why", "Yes, endorse",
                               "Not now"));
  }
  // a backup notice with a cancel button, and one with only its button
  {
    OnDialog on([](QDialog* d) {
      CHECK(d->objectName() == "profileBackupPromptDialog");
      CHECK(d->width() == 540);
      CHECK(buttonWithText(d, "Later") != nullptr);
      buttonWithText(d, "Restore")->click();
    });
    CHECK(showProfileBackupPrompt(&parent, "Restore", "Restore it?", "Why", "Restore", "Later"));
    CHECK(on.seen == 1);
  }
  {
    OnDialog on([](QDialog* d) { buttonWithText(d, "Later")->click(); });
    CHECK(!showProfileBackupPrompt(&parent, "Restore", "Restore it?", "Why", "Restore", "Later"));
  }
  {
    OnDialog on([](QDialog* d) {
      int buttons = 0;
      for (auto* b : d->findChildren<QPushButton*>()) {
        buttons += b->isVisible() ? 1 : 0;
      }
      CHECK(buttons == 1);
      buttonWithText(d, "OK")->click();
    });
    CHECK(showProfileBackupPrompt(&parent, "Done", "Saved", "Text", "OK"));
  }
}

void backupContents()
{
  QWidget parent;
  // both parts, as asked
  {
    OnDialog on([](QDialog* d) {
      CHECK(d->objectName() == "profileBackupDialog");
      CHECK(d->windowTitle() == "Create profile backup");
      auto* mods    = d->findChild<QCheckBox*>("backupModList");
      auto* plugins = d->findChild<QCheckBox*>("backupPluginOrder");
      CHECK(mods->isChecked());
      CHECK(plugins->isChecked());
      CHECK(plugins->isEnabled());
      CHECK(d->findChild<QLabel*>("backupPluginOrderDetails")->text().contains("load order"));
      auto* create = buttonWithText(d, "Create backup");
      // nothing ticked: nothing to create
      mods->setChecked(false);
      plugins->setChecked(false);
      CHECK(!create->isEnabled());
      plugins->setChecked(true);
      CHECK(create->isEnabled());
      mods->setChecked(true);
      create->click();
    });
    const auto s = chooseProfileBackupContents(&parent, true, true, true);
    CHECK(s.accepted && s.modList && s.pluginOrder);
  }
  // only the mod list ticked
  {
    OnDialog on([](QDialog* d) { buttonWithText(d, "Create backup")->click(); });
    const auto s = chooseProfileBackupContents(&parent, true, false, true);
    CHECK(s.accepted && s.modList && !s.pluginOrder);
  }
  // no plugins in this profile: the plugin order can't be chosen
  {
    OnDialog on([](QDialog* d) {
      auto* plugins = d->findChild<QCheckBox*>("backupPluginOrder");
      CHECK(!plugins->isEnabled());
      CHECK(!plugins->isChecked());
      CHECK(d->findChild<QLabel*>("backupPluginOrderDetails")->text().contains("No ESP"));
      auto* create = buttonWithText(d, "Create backup");
      CHECK(!create->isEnabled());
      d->findChild<QCheckBox*>("backupModList")->setChecked(true);
      CHECK(create->isEnabled());
      create->click();
    });
    const auto s = chooseProfileBackupContents(&parent, false, true, false);
    CHECK(s.accepted && s.modList && !s.pluginOrder);
  }
  // cancelled: nothing
  {
    OnDialog on([](QDialog* d) { buttonWithText(d, "Cancel")->click(); });
    const auto s = chooseProfileBackupContents(&parent, true, true, true);
    CHECK(!s.accepted && !s.modList && !s.pluginOrder);
  }

  // whether the profile has a plugin order to back up
  {
    World w("plugins");
    CHECK(!profileHasPluginOrderData(*w.core));
    w.core->plugins.names = {"Skyrim.esm"};
    CHECK(profileHasPluginOrderData(*w.core));
  }

  // the list of backups to restore: four rows at most before it scrolls
  for (int n : {0, 1, 3, 4, 9}) {
    SelectionDialog dialog("Choose a backup", &parent);
    for (int i = 0; i < n; ++i) {
      dialog.addChoice(QString("Backup %1").arg(i), "a description", i);
    }
    if (auto* area = dialog.findChild<QScrollArea*>("scrollArea")) {
      area->setMinimumHeight(300);
    }
    resizeBackupSelectionDialog(dialog);
    CHECK(dialog.minimumSize() == QSize(520, 250));
    CHECK(dialog.width() == 700);
    CHECK(dialog.height() == std::max(250, std::min(460, 200 + std::min(n, 4) * 76)));
    if (auto* area = dialog.findChild<QScrollArea*>("scrollArea")) {
      CHECK(area->minimumHeight() == 0);
    }
  }
}

// =============================================================================
// Ctrl+F and Esc of the lists' filters

void filterShortcuts()
{
  QWidget window;
  auto* list = new QTreeView(&window);
  auto* edit = new QLineEdit(&window);
  setFilterShortcuts(list, edit);
  window.show();
  const auto shortcuts = [](QWidget* w, const QKeySequence& key) {
    std::vector<QShortcut*> found;
    for (auto* s : w->findChildren<QShortcut*>(Qt::FindDirectChildrenOnly)) {
      if (s->key() == key) {
        CHECK(!s->autoRepeat());
        CHECK(s->context() == Qt::WidgetWithChildrenShortcut);
        found.push_back(s);
      }
    }
    return found;
  };
  // on the list and on the filter itself
  for (QWidget* w : {static_cast<QWidget*>(list), static_cast<QWidget*>(edit)}) {
    const auto find  = shortcuts(w, QKeySequence::Find);
    const auto reset = shortcuts(w, QKeySequence(Qt::Key_Escape));
    CHECK(find.size() == 1);
    CHECK(reset.size() == 1);
    if (find.size() != 1 || reset.size() != 1) {
      continue;
    }
    // Ctrl+F: to the filter, its text selected
    edit->setText("skyui");
    list->setFocus();
    emit find.front()->activated();
    CHECK(edit->selectedText() == "skyui");
    // Esc: the filter empty, back to the list
    emit reset.front()->activated();
    CHECK(edit->text().isEmpty());
  }
}

#include "mainwindow_window.inc"
#include "mainwindow_bar.inc"
#include "mainwindow_close.inc"
#include "mainwindow_profiles.inc"
#include "mainwindow_backups.inc"
#include "mainwindow_menus.inc"
#include "mainwindow_nexus.inc"

}  // namespace

int main(int argc, char** argv)
{
  // a 1920 x 1080 screen: the offscreen platform's own is narrower than the main window.
  // Its file is named relative to the working folder (the platform splits its arguments
  // at ":", so a drive letter can't be in it)
  const QString screens = kit::scratch("mainwindow-screen");
  kit::write(screens + "/screen.json",
             R"({"screens":[{"name":"test","x":0,"y":0,"width":1920,"height":1080}]})");
  QDir::setCurrent(screens);
  static char offscreen[] = "offscreen:configfile=screen.json";
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "offscreen") == 0) {
      argv[i] = offscreen;
    }
  }
  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  ::SetUnhandledExceptionFilter(reportCrash);
  QStandardPaths::setTestModeEnabled(true);
  // the log's list, as main() makes it
  LogModel::create();
  kit::captureLog("mainwindow_test");

  // everything under the temp folder: the global settings beside a program folder of
  // the test's own (portable, so never in AppData), the categories in its data folder
  g_root = kit::scratch("mainwindow");
  QDir().mkpath(g_root + "/app");
  kit::write(g_root + "/app/portable.txt");
  GlobalSettings::setApplicationDirectory(g_root + "/app");
  QDir().mkpath(g_root + "/appdata");
  qApp->setProperty("dataPath", g_root + "/appdata");

  // nothing is opened in the shell or a browser: what would be is noted
  shellseam::setShellExecute([](SHELLEXECUTEINFOW* info) -> BOOL {
    mw::note("shell " + QString::fromWCharArray(info->lpFile ? info->lpFile : L""));
    if (info->lpParameters != nullptr) {
      mw::note("shellparams " + QString::fromWCharArray(info->lpParameters));
    }
    if (mw::shellStarts) {
      info->hProcess = nullptr;
      return TRUE;
    }
    ::SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
  });
  mw::UrlCatcher urls;
  for (const char* scheme : {"http", "https", "file", "nxm"}) {
    QDesktopServices::setUrlHandler(scheme, &urls, "open");
  }

  // a window nobody answers would hold the test for ever: said, and closed
  QTimer stray;
  QPointer<QWidget> seen;
  int seconds = 0;
  QObject::connect(&stray, &QTimer::timeout, [&] {
    QWidget* w = QApplication::activeModalWidget();
    if (w == nullptr || w != seen) {
      seen    = w;
      seconds = 0;
      return;
    }
    if (++seconds >= 5) {
      auto* box = qobject_cast<QMessageBox*>(w);
      std::printf("FAIL a window nobody answered: %s | %s\n", qUtf8Printable(w->windowTitle()),
                  box ? qUtf8Printable(box->text()) : w->metaObject()->className());
      ++kit::failed;
      seconds = 0;
      w->close();
    }
  });
  stray.start(1000);

  const std::vector<std::pair<const char*, void (*)()>> tests = {
      {"smoke", smoke},
      {"toolbarSizes", toolbarSizes},
      {"webEngineHelper", webEngineHelper},
      {"listingOwner", listingOwner},
      {"listingOwnerAfterFailure", listingOwnerAfterFailure},
      {"logTitleBar", logTitleBar},
      {"logFoldAtStart", logFoldAtStart},
      {"logFloating", logFloating},
      {"logRestoredFloating", logRestoredFloating},
      {"logControlButtons", logControlButtons},
      {"columnSizer", columnSizer},
      {"prompts", prompts},
      {"backupContents", backupContents},
      {"filterShortcuts", filterShortcuts},
      {"webEngine", webEngine},
      {"chrome", chrome},
      {"gameTabs", gameTabs},
      {"listColumns", listColumns},
      {"wiring", wiring},
      {"resumedList", resumedList},
      {"modCategories", modCategories},
      {"fixedInstance", fixedInstance},
      {"updatedFromOlder", updatedFromOlder},
      {"commandBar", commandBar},
      {"viewMenus", viewMenus},
      {"pinnedPrograms", pinnedPrograms},
      {"toolsMenu", toolsMenu},
      {"modPagePlugins", modPagePlugins},
      {"problems", problems},
      {"about", about},
      {"helpMenu", helpMenu},
      {"helpForGames", helpForGames},
      {"firstShow", firstShow},
      {"closing", closing},
      {"exitQuestions", exitQuestions},
      {"pluginRequests", pluginRequests},
      {"eventsWatched", eventsWatched},
      {"savedLayout", savedLayout},
      {"savedProgram", savedProgram},
      {"oldLayouts", oldLayouts},
      {"profileBox", profileBox},
      {"profilesFolderMoved", profilesFolderMoved},
      {"programsBox", programsBox},
      {"pinnedGone", pinnedGone},
      {"modPageMenu", modPageMenu},
      {"archiveList", archiveList},
      {"archiveExtraction", archiveExtraction},
      {"archiveListRebuilt", archiveListRebuilt},
      {"backupsMade", backupsMade},
      {"backupOfNothing", backupOfNothing},
      {"pluginOrderTrimmed", pluginOrderTrimmed},
      {"modListRestored", modListRestored},
      {"pluginOrderRestored", pluginOrderRestored},
      {"backupsDeleted", backupsDeleted},
      {"firstStartQuestions", firstStartQuestions},
      {"leftoversOffered", leftoversOffered},
      {"scriptExtenderOffer", scriptExtenderOffer},
      {"windowDrops", windowDrops},
      {"deployedSign", deployedSign},
      {"gameFilesWindow", gameFilesWindow},
      {"guideLogo", guideLogo},
      {"windowRequests", windowRequests},
      {"programsFromMods", programsFromMods},
      {"modUpdatesAfterInstall", modUpdatesAfterInstall},
      {"modMoves", modMoves},
      {"foldersMenu", foldersMenu},
      {"programShortcuts", programShortcuts},
      {"settingsChanged", settingsChanged},
      {"categoriesFromNexus", categoriesFromNexus},
      {"nexusButton", nexusButton},
      {"pagelessCategories", pagelessCategories},
      {"pagelessNexusButton", pagelessNexusButton},
      {"categoriesRemoved", categoriesRemoved},
      {"pendingCollection", pendingCollection},
      {"lastCrash", lastCrash},
      {"firstSteps", firstSteps},
      {"collectionBrowsing", collectionBrowsing},
      {"collectionWindow", collectionWindow},
      {"collectionProfile", collectionProfile},
      {"profileRowsMoved", profileRowsMoved},
      {"wabbajackWindows", wabbajackWindows},
      {"languageChanged", languageChanged},
      {"updateNotices", updateNotices},
      {"sortButton", sortButton},
      {"endorsing", endorsing},
      {"nexusEndorsements", nexusEndorsements},
      {"nexusUpdateInfo", nexusUpdateInfo},
      {"nexusUpdatedFiles", nexusUpdatedFiles},
      {"nexusModInfo", nexusModInfo},
      {"nexusTracked", nexusTracked},
      {"nexusServers", nexusServers},
      {"nexusCategoryImport", nexusCategoryImport},
      {"autoNexusCategories", autoNexusCategories},
      {"nexusFailures", nexusFailures},
      {"dragDropState", dragDropState},
      {"endorsementsByDomain", endorsementsByDomain},
      {"trackedByDomain", trackedByDomain},
      {"updatesBySharedDomain", updatesBySharedDomain},
      {"updatesByOtherDomain", updatesByOtherDomain},
      {"removedFromNexus", removedFromNexus},
      {"emptyCategoryImport", emptyCategoryImport},
      {"waitingNoticeWithdrawn", waitingNoticeWithdrawn},
      {"endorsementAfterRestart", endorsementAfterRestart},
      {"listingOwnerCheckFailed", listingOwnerCheckFailed},
      {"updateChainLoop", updateChainLoop},
  };
  const QStringList only = qEnvironmentVariable("MO2R_MW_ONLY").split(',', Qt::SkipEmptyParts);
  for (const auto& [name, test] : tests) {
    if (!only.isEmpty() && !only.contains(name)) {
      continue;
    }
    std::printf("== %s\n", name);
    std::fflush(stdout);
    try {
      test();
    } catch (const std::exception& e) {
      std::printf("FAIL %s threw: %s\n", name, e.what());
      ++kit::failed;
    }
  }
  shellseam::setShellExecute(nullptr);
  return kit::finish("mainwindow_test");
}

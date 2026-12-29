// MO2 Revamped: tests for usvfsconnector.cpp (not shipped): the parameters and lists handed
// to usvfs when MO2 starts and when the settings change, the name of the shared memory, the
// log thread, the progress window while the mods are linked (and Cancel), the forced
// libraries and the list of processes running under the virtual file system.
//
// usvfsconnector.cpp is part of this translation unit. The usvfs API is made of the fakes
// below, which only note what they were asked: no usvfs, no virtual file system and no
// hooks. Settings and OrganizerCore are stand-ins. The only processes opened are this exe,
// started again as a harmless child that waits to be ended. Everything is in the temp
// folder; the progress window is real, so the test runs on the private desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests usvfsconnector_test
#define SETTINGS_H
#define ORGANIZERCORE_H

#include "envdump.h"

#include <log.h>
#include <utility.h>

#include <QString>
#include <QStringList>

#include <chrono>
#include <string>

// ---------------------------------------------------------------- the program's stand-ins

struct FakeDiagnostics
{
  MOBase::log::Levels level      = MOBase::log::Debug;
  env::CoreDumpTypes dumps       = env::CoreDumpTypes::Mini;
  std::chrono::seconds delay     = std::chrono::seconds(0);

  MOBase::log::Levels logLevel() const { return level; }
  env::CoreDumpTypes coreDumpType() const { return dumps; }
  std::chrono::seconds spawnDelay() const { return delay; }
};

class Settings
{
public:
  FakeDiagnostics diag;
  QString file;
  QString blacklist;
  QStringList suffixes;
  QStringList directories;

  static Settings& instance()
  {
    static Settings s;
    return s;
  }

  const FakeDiagnostics& diagnostics() const { return diag; }
  QString filename() const { return file; }
  QString executablesBlacklist() const { return blacklist; }
  QStringList skipFileSuffixes() const { return suffixes; }
  QStringList skipDirectories() const { return directories; }
};

class OrganizerCore
{
public:
  static std::wstring getGlobalCoreDumpPath() { return L"C:\\dumps\\\x00e1"; }
};

#define USVFSCONNECTOR_TEST_EXPORTS
#include "usvfsconnector.cpp"


#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QProgressDialog>
#include <QTimer>

#include <deque>
#include <mutex>
#include <thread>

// shared/util.cpp installs the crash handlers on the threads it starts
void setExceptionHandlers() {}

// ---------------------------------------------------------------- the fake usvfs

struct usvfsParameters
{
  std::string instance;
  bool debugMode              = true;
  LogLevel logLevel           = LogLevel::Debug;
  CrashDumpsType crashDumps   = CrashDumpsType::None;
  std::string crashDumpsPath;
  int delay = -1;
};

namespace fake
{
std::mutex mutex;
std::vector<std::string> calls;

// the parameters of the last usvfsCreateVFS or usvfsUpdateParameters
usvfsParameters last;
int parametersAlive = 0;

// the version usvfs reports (null: none)
const char* version = "0.5.test";

// the messages usvfsGetLogMessages hands out, one by one
std::deque<std::string> messages;
std::atomic<int> emptyLogReads{0};

// usvfsGetVFSProcessList2
bool listWorks = true;
std::vector<DWORD> pids;

// usvfsVirtualLinkDirectoriesStatic waits here, after its first link, for the test to
// press Cancel
std::atomic<bool> holdBatch{false};
std::atomic<bool> batchHeld{false};
std::atomic<bool> releaseBatch{false};
// the thread that made the links
std::thread::id linkThread;

void note(const std::string& call)
{
  std::scoped_lock lock(mutex);
  calls.push_back(call);
}

std::vector<std::string> take()
{
  std::scoped_lock lock(mutex);
  std::vector<std::string> result;
  result.swap(calls);
  return result;
}

// a third-party usvfs_x64.dll without MO2 Revamped's batch exports
bool thirdPartyUsvfs = false;

std::string narrow(LPCWSTR s)
{
  return QString::fromWCharArray(s).toStdString();
}
}  // namespace fake

usvfsParameters* usvfsCreateParameters()
{
  ++fake::parametersAlive;
  return new usvfsParameters;
}

void usvfsFreeParameters(usvfsParameters* p)
{
  --fake::parametersAlive;
  delete p;
}

void usvfsSetInstanceName(usvfsParameters* p, const char* name)
{
  p->instance = name;
}

void usvfsSetDebugMode(usvfsParameters* p, BOOL debugMode)
{
  p->debugMode = debugMode != FALSE;
}

void usvfsSetLogLevel(usvfsParameters* p, LogLevel level)
{
  p->logLevel = level;
}

void usvfsSetCrashDumpType(usvfsParameters* p, CrashDumpsType type)
{
  p->crashDumps = type;
}

void usvfsSetCrashDumpPath(usvfsParameters* p, const char* path)
{
  p->crashDumpsPath = path;
}

void usvfsSetProcessDelay(usvfsParameters* p, int milliseconds)
{
  p->delay = milliseconds;
}

const char* usvfsLogLevelToString(LogLevel)
{
  return "level";
}

const char* usvfsCrashDumpTypeToString(CrashDumpsType)
{
  return "dumps";
}

void WINAPI usvfsInitLogging(bool toLocal)
{
  fake::note(std::string("initLogging ") + (toLocal ? "local" : "shared"));
}

BOOL WINAPI usvfsCreateVFS(const usvfsParameters* p)
{
  fake::last = *p;
  fake::note("createVFS");
  return TRUE;
}

void WINAPI usvfsUpdateParameters(usvfsParameters* p)
{
  fake::last = *p;
  fake::note("updateParameters");
}

void WINAPI usvfsDisconnectVFS()
{
  fake::note("disconnect");
}

const char* WINAPI usvfsVersionString()
{
  return fake::version;
}

VOID WINAPI usvfsClearExecutableBlacklist()
{
  fake::note("clearBlacklist");
}

VOID WINAPI usvfsBlacklistExecutable(LPCWSTR name)
{
  fake::note("blacklist [" + fake::narrow(name) + "]");
}

VOID WINAPI usvfsClearSkipFileSuffixes()
{
  fake::note("clearSuffixes");
}

VOID WINAPI usvfsAddSkipFileSuffix(LPCWSTR suffix)
{
  fake::note("suffix [" + fake::narrow(suffix) + "]");
}

VOID WINAPI usvfsClearSkipDirectories()
{
  fake::note("clearDirectories");
}

VOID WINAPI usvfsAddSkipDirectory(LPCWSTR directory)
{
  fake::note("directory [" + fake::narrow(directory) + "]");
}

VOID WINAPI usvfsClearLibraryForceLoads()
{
  fake::note("clearForced");
}

VOID WINAPI usvfsForceLoadLibrary(LPCWSTR process, LPCWSTR library)
{
  fake::note("forced " + fake::narrow(process) + " " + fake::narrow(library));
}

void WINAPI usvfsClearVirtualMappings()
{
  fake::note("clearMappings");
}

void WINAPI usvfsReserveVirtualMappings(size_t directoryLinks)
{
  fake::note("reserve " + std::to_string(directoryLinks));
}

BOOL WINAPI usvfsVirtualLinkFile(LPCWSTR source, LPCWSTR destination, unsigned int flags)
{
  fake::linkThread = std::this_thread::get_id();
  fake::note("file " + fake::narrow(source) + " > " + fake::narrow(destination) + " " +
             std::to_string(flags));
  return TRUE;
}

BOOL WINAPI usvfsVirtualLinkDirectoryStatic(LPCWSTR source, LPCWSTR destination,
                                            unsigned int flags)
{
  fake::linkThread = std::this_thread::get_id();
  fake::note("single " + fake::narrow(source) + " > " + fake::narrow(destination) + " " +
             std::to_string(flags));
  if (fake::holdBatch && !fake::batchHeld) {
    fake::batchHeld = true;
    for (int n = 0; n < 1000 && !fake::releaseBatch; ++n) {
      ::Sleep(10);
    }
  }
  return TRUE;
}

BOOL WINAPI usvfsVirtualLinkDirectoriesStatic(const usvfsDirectoryLink* links,
                                              size_t count, BOOL* results,
                                              usvfsLinkProgressCallback progress,
                                              void* userData)
{
  fake::linkThread = std::this_thread::get_id();
  fake::note("batch " + std::to_string(count) + (results ? " results" : ""));
  for (size_t i = 0; i < count; ++i) {
    fake::note("dir " + fake::narrow(links[i].source) + " > " +
               fake::narrow(links[i].destination) + " " + std::to_string(links[i].flags));
    if (i == 0 && fake::holdBatch) {
      fake::batchHeld = true;
      for (int n = 0; n < 1000 && !fake::releaseBatch; ++n) {
        ::Sleep(10);
      }
    }
    if (!progress(i + 1, userData)) {
      fake::note("stopped");
      return FALSE;
    }
  }
  return TRUE;
}

bool WINAPI usvfsGetLogMessages(LPSTR buffer, size_t size, bool blocking)
{
  std::scoped_lock lock(fake::mutex);
  if (blocking || fake::messages.empty()) {
    ++fake::emptyLogReads;
    return false;
  }
  strncpy_s(buffer, size, fake::messages.front().c_str(), _TRUNCATE);
  fake::messages.pop_front();
  return true;
}

BOOL WINAPI usvfsGetVFSProcessList2(size_t* count, DWORD** buffer)
{
  if (!fake::listWorks) {
    return FALSE;
  }
  *count  = fake::pids.size();
  *buffer = nullptr;
  if (!fake::pids.empty()) {
    // released by the caller with free()
    *buffer = static_cast<DWORD*>(std::malloc(fake::pids.size() * sizeof(DWORD)));
    std::copy(fake::pids.begin(), fake::pids.end(), *buffer);
  }
  return TRUE;
}

// ---------------------------------------------------------------- the tests

// the lookup in the loaded dll, made of the fakes; none for a third-party usvfs
static UsvfsBatchExports usvfsBatchExports()
{
  if (fake::thirdPartyUsvfs) {
    return {};
  }
  return {&usvfsReserveVirtualMappings, &usvfsVirtualLinkDirectoriesStatic};
}

namespace
{
QString g_root;

using Calls = std::vector<std::string>;

bool has(const Calls& calls, const std::string& call)
{
  return std::find(calls.begin(), calls.end(), call) != calls.end();
}

// the calls that start with this
Calls starting(const Calls& calls, const std::string& start)
{
  Calls result;
  for (const auto& c : calls) {
    if (c.rfind(start, 0) == 0) {
      result.push_back(c);
    }
  }
  return result;
}

bool waitFor(const std::function<bool()>& done, int ms = 5000)
{
  QElapsedTimer t;
  t.start();
  while (!done()) {
    if (t.elapsed() > ms) {
      return false;
    }
    QThread::msleep(5);
  }
  return true;
}

void testNames()
{
  // the same settings file, however it is written, has the same name
  const std::string a = makeShmId("C:/mo2/a/ModOrganizer.ini");
  CHECK(makeShmId("c:/MO2/A/./modorganizer.INI") == a);
  CHECK(makeShmId("C:/mo2/b/ModOrganizer.ini") != a);
  CHECK(a.size() == 25);
  CHECK(a.rfind("mo2r_", 0) == 0);
  CHECK(a.substr(a.size() - 4) == "_vfs");

  // another build of MO2, or another usvfs, has its own
  qApp->setProperty("revampedBuild", "other build");
  CHECK(makeShmId("C:/mo2/a/ModOrganizer.ini") != a);
  qApp->setProperty("revampedBuild", "build 1");
  CHECK(makeShmId("C:/mo2/a/ModOrganizer.ini") == a);

  fake::version = "0.6";
  CHECK(makeShmId("C:/mo2/a/ModOrganizer.ini") != a);
  fake::version = nullptr;
  const std::string none = makeShmId("C:/mo2/a/ModOrganizer.ini");
  CHECK(none != a);
  CHECK(none.size() == 25);
  fake::version = "0.5.test";
}

void testLevels()
{
  CHECK(toUsvfsLogLevel(MOBase::log::Debug) == LogLevel::Debug);
  CHECK(toUsvfsLogLevel(MOBase::log::Info) == LogLevel::Info);
  CHECK(toUsvfsLogLevel(MOBase::log::Warning) == LogLevel::Warning);
  CHECK(toUsvfsLogLevel(MOBase::log::Error) == LogLevel::Error);
  CHECK(toUsvfsLogLevel(static_cast<MOBase::log::Levels>(99)) == LogLevel::Debug);

  CHECK(toUsvfsCrashDumpsType(env::CoreDumpTypes::None) == CrashDumpsType::None);
  CHECK(toUsvfsCrashDumpsType(env::CoreDumpTypes::Mini) == CrashDumpsType::Mini);
  CHECK(toUsvfsCrashDumpsType(env::CoreDumpTypes::Data) == CrashDumpsType::Data);
  CHECK(toUsvfsCrashDumpsType(env::CoreDumpTypes::Full) == CrashDumpsType::Full);
  CHECK(toUsvfsCrashDumpsType(static_cast<env::CoreDumpTypes>(99)) ==
        CrashDumpsType::Mini);

  CHECK(std::string(UsvfsConnectorException("no").what()) == "no");
}

QString logFile()
{
  const auto files = QDir(g_root + "/data/logs").entryList({"usvfs-*.log"}, QDir::Files);
  return files.size() == 1 ? g_root + "/data/logs/" + files.first() : QString();
}

void testStartAndStop()
{
  auto& s        = Settings::instance();
  s.file         = g_root + "/instance/ModOrganizer.ini";
  s.diag.level   = MOBase::log::Warning;
  s.diag.dumps   = env::CoreDumpTypes::Data;
  s.diag.delay   = std::chrono::seconds(3);
  s.blacklist    = " Chrome.exe ;; Steam.exe;   ;";
  s.suffixes     = {".mohidden", "", ".bak"};
  s.directories  = {".git", "instructions"};
  fake::take();
  kit::logLines().clear();
  {
    std::scoped_lock lock(fake::mutex);
    fake::messages = {"first", "second \xc3\xa1"};
  }
  fake::emptyLogReads = 0;

  {
    UsvfsConnector connector;

    CHECK(fake::parametersAlive == 0);
    CHECK(fake::last.instance == makeShmId(s.file));
    CHECK(!fake::last.debugMode);
    CHECK(fake::last.logLevel == LogLevel::Warning);
    CHECK(fake::last.crashDumps == CrashDumpsType::Data);
    CHECK(fake::last.delay == 3000);
    CHECK(fake::last.crashDumpsPath == "C:\\dumps\\\xc3\xa1");

    const Calls calls = fake::take();
    CHECK(calls == Calls{"initLogging shared", "createVFS", "clearBlacklist",
                         "blacklist [Chrome.exe]", "blacklist [Steam.exe]",
                         "clearSuffixes", "suffix [.mohidden]", "suffix [.bak]",
                         "clearDirectories", "directory [.git]",
                         "directory [instructions]", "clearForced"});
    CHECK(kit::logHas("initializing usvfs", false));

    // the log thread writes what usvfs logs, then waits for more
    CHECK(waitFor([] {
      return fake::emptyLogReads > 3;
    }));
    CHECK(kit::read(logFile()).replace("\r", "") == "first\nsecond \xc3\xa1\n");
    {
      std::scoped_lock lock(fake::mutex);
      fake::messages = {"later"};
    }
    CHECK(waitFor([] {
      return kit::read(logFile()).contains("later");
    }));
  }

  CHECK(fake::take() == Calls{"disconnect"});
  // nothing reads the log after the connector is gone
  const int reads = fake::emptyLogReads;
  QThread::msleep(300);
  CHECK(fake::emptyLogReads == reads);
}

void testParams()
{
  UsvfsConnector connector;
  fake::take();

  connector.updateParams(MOBase::log::Error, env::CoreDumpTypes::Full,
                         QString::fromUtf8("D:/crash \xc3\xb1"), std::chrono::seconds(2),
                         "a.exe; ;b.exe", {"", ".x"}, {"skip me"});
  CHECK(fake::parametersAlive == 0);
  CHECK(!fake::last.debugMode);
  CHECK(fake::last.instance.empty());  // the name isn't changed
  CHECK(fake::last.logLevel == LogLevel::Error);
  CHECK(fake::last.crashDumps == CrashDumpsType::Full);
  CHECK(fake::last.crashDumpsPath == "D:/crash \xc3\xb1");
  CHECK(fake::last.delay == 2000);
  CHECK(fake::take() == Calls{"updateParameters", "clearBlacklist", "blacklist [a.exe]",
                              "blacklist [b.exe]", "clearSuffixes", "suffix [.x]",
                              "clearDirectories", "directory [skip me]"});

  // empty lists only clear
  connector.updateParams(MOBase::log::Info, env::CoreDumpTypes::None, QString(),
                         std::chrono::seconds(0), "", {}, {});
  CHECK(fake::take() == Calls{"updateParameters", "clearBlacklist", "clearSuffixes",
                              "clearDirectories"});

  // the forced libraries go from the last to the first (usvfs loads them in reverse),
  // and only the enabled ones
  QList<MOBase::ExecutableForcedLoadSetting> forced;
  forced << MOBase::ExecutableForcedLoadSetting("game.exe", "one.dll").withEnabled(true)
         << MOBase::ExecutableForcedLoadSetting("game.exe", "off.dll").withEnabled(false)
         << MOBase::ExecutableForcedLoadSetting("other.exe", "two.dll").withEnabled(true);
  connector.updateForcedLibraries(forced);
  CHECK(fake::take() == Calls{"clearForced", "forced other.exe two.dll",
                              "forced game.exe one.dll"});
  connector.updateForcedLibraries({});
  CHECK(fake::take() == Calls{"clearForced"});
}

void testMapping()
{
  UsvfsConnector connector;
  fake::take();
  kit::logLines().clear();

  const MappingType mapping = {{"c:/mods/a", "d:/game/data", true, false},
                               {"c:/mods/b", "d:/game/data", true, true},
                               {"c:/profile/plugins.txt", "e:/plugins.txt", false, false},
                               {"c:/profile/x.ini", "e:/x.ini", false, true},
                               {"c:/overwrite", "d:/game/data", true, true}};
  const auto mainThread = std::this_thread::get_id();
  connector.updateMapping(mapping);
  CHECK(fake::linkThread != mainThread);

  const std::string recursive = std::to_string(LINKFLAG_RECURSIVE);
  const std::string creating  = std::to_string(LINKFLAG_RECURSIVE | LINKFLAG_CREATETARGET);
  CHECK(fake::take() ==
        Calls{"clearMappings", "reserve 3", "batch 2",
              "dir c:/mods/a > d:/game/data " + recursive,
              "dir c:/mods/b > d:/game/data " + creating,
              "file c:/profile/plugins.txt > e:/plugins.txt 0",
              "file c:/profile/x.ini > e:/x.ini 0", "batch 1",
              "dir c:/overwrite > d:/game/data " + creating});
  CHECK(kit::logHas("VFS mappings updated, linked 3 dirs and 2 files", false));

  // nothing to link
  connector.updateMapping({});
  CHECK(fake::take() == Calls{"clearMappings", "reserve 0"});
  CHECK(kit::logHas("linked 0 dirs and 0 files"));
}

// a third-party usvfs (Faster USVFS, Parallel USVFS) has no reserve and no batch
// call: the folders are linked one by one, in the same order, with a warning once
void testThirdPartyUsvfs()
{
  UsvfsConnector connector;
  fake::take();
  kit::logLines().clear();
  fake::thirdPartyUsvfs = true;

  const MappingType mapping = {{"c:/mods/a", "d:/game/data", true, false},
                               {"c:/profile/plugins.txt", "e:/plugins.txt", false, false},
                               {"c:/overwrite", "d:/game/data", true, true}};
  connector.updateMapping(mapping);
  const std::string recursive = std::to_string(LINKFLAG_RECURSIVE);
  const std::string creating  = std::to_string(LINKFLAG_RECURSIVE | LINKFLAG_CREATETARGET);
  CHECK(fake::take() == Calls{"clearMappings",
                              "single c:/mods/a > d:/game/data " + recursive,
                              "file c:/profile/plugins.txt > e:/plugins.txt 0",
                              "single c:/overwrite > d:/game/data " + creating});
  CHECK(kit::logHas("linked 2 dirs and 1 files", false));
  CHECK(kit::logHas("third-party usvfs_x64.dll", false));

  fake::thirdPartyUsvfs = false;
}

// presses Cancel in the progress window while the first folder is being linked;
// `oneByOne`: with a usvfs that links the folders one at a time
void testCancel(bool oneByOne = false)
{
  fake::thirdPartyUsvfs = oneByOne;
  UsvfsConnector connector;
  fake::take();
  kit::logLines().clear();

  fake::holdBatch    = true;
  fake::batchHeld    = false;
  fake::releaseBatch = false;

  QString title, label;
  int maximum  = -1;
  bool pressed = false;
  bool modal   = false;
  QTimer presser;
  presser.setInterval(10);
  QObject::connect(&presser, &QTimer::timeout, [&] {
    if (!fake::batchHeld) {
      return;
    }
    for (QWidget* w : QApplication::topLevelWidgets()) {
      if (auto* progress = qobject_cast<QProgressDialog*>(w);
          progress != nullptr && progress->isVisible() && !pressed) {
        pressed = true;
        title   = progress->windowTitle();
        label   = progress->labelText();
        maximum = progress->maximum();
        // nothing else in MO2 can be clicked or typed into meanwhile
        modal = progress->windowModality() == Qt::ApplicationModal &&
                QApplication::activeModalWidget() == progress;
        progress->cancel();
        // the poll sees it within its next ticks
        QTimer::singleShot(300, [] {
          fake::releaseBatch = true;
        });
      }
    }
  });
  presser.start();

  const MappingType mapping = {{"a", "b", true, false},
                               {"c", "d", true, false},
                               {"e", "f", false, false}};
  QString thrown;
  try {
    connector.updateMapping(mapping);
  } catch (const UsvfsConnectorException& e) {
    thrown = e.what();
  }
  presser.stop();
  fake::holdBatch       = false;
  fake::thirdPartyUsvfs = false;

  CHECK(pressed);
  CHECK(modal);
  // and Cancel, an error for the caller, lifts the block
  CHECK(QApplication::activeModalWidget() == nullptr);
  CHECK(title == "Starting the program");
  CHECK(label == "Preparing the mods for the program");
  CHECK(maximum == 3);
  CHECK(thrown == "VFS mapping canceled by user");
  // stopped after the folder under way; the mappings made so far are removed
  const Calls calls = fake::take();
  if (oneByOne) {
    // the second folder isn't linked once Cancel was pressed during the first
    CHECK(calls == Calls{"clearMappings", "single a > b " + std::to_string(LINKFLAG_RECURSIVE),
                         "clearMappings"});
  } else {
    CHECK(calls == Calls{"clearMappings", "reserve 2", "batch 2",
                         "dir a > b " + std::to_string(LINKFLAG_RECURSIVE), "stopped",
                         "clearMappings"});
  }
  CHECK(!kit::logHas("VFS mappings updated"));
  // a cancel frees the connector for the next start
  CHECK(!connector.isUpdatingMapping());
}

// a second start while the first one's mods are being linked (the progress
// window keeps the event loop going): turned away, the first goes on untouched
void testSecondStart()
{
  UsvfsConnector connector;
  fake::take();
  kit::logLines().clear();
  CHECK(!connector.isUpdatingMapping());

  fake::holdBatch    = true;
  fake::batchHeld    = false;
  fake::releaseBatch = false;

  bool tried = false;
  bool busy  = false;
  bool modal = false;
  QString thrown;
  // as a start forwarded by a second instance: it still arrives while the
  // progress window blocks the rest of MO2
  QTimer second;
  second.setInterval(10);
  QObject::connect(&second, &QTimer::timeout, [&] {
    if (!fake::batchHeld || tried) {
      return;
    }
    tried = true;
    busy  = connector.isUpdatingMapping();
    modal = qobject_cast<QProgressDialog*>(QApplication::activeModalWidget()) != nullptr;
    try {
      connector.updateMapping({{"x", "y", true, false}});
    } catch (const UsvfsConnectorException& e) {
      thrown = e.what();
    }
    fake::releaseBatch = true;
  });
  second.start();
  connector.updateMapping({{"a", "b", true, false}, {"c", "d", false, false}});
  second.stop();
  fake::holdBatch = false;

  CHECK(tried && busy && modal);
  CHECK(thrown == "VFS mapping already in progress");
  CHECK(QApplication::activeModalWidget() == nullptr);
  CHECK(kit::logHas("not preparing the mods again while they are being prepared", false));
  // the first one's mappings only, cleared once
  CHECK(fake::take() == Calls{"clearMappings", "reserve 1", "batch 1",
                              "dir a > b " + std::to_string(LINKFLAG_RECURSIVE),
                              "file c > d 0"});
  CHECK(kit::logHas("VFS mappings updated, linked 1 dirs and 1 files"));
  CHECK(!connector.isUpdatingMapping());

  // and the next start works
  connector.updateMapping({});
  CHECK(fake::take() == Calls{"clearMappings", "reserve 0"});
}

// this exe again, doing nothing until the test ends it
HANDLE startChild(DWORD& pid)
{
  wchar_t exe[MAX_PATH] = {};
  ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring command = L"\"" + std::wstring(exe) + L"\" --child";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!::CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
    return nullptr;
  }
  ::CloseHandle(pi.hThread);
  pid = pi.dwProcessId;
  return pi.hProcess;
}

void testProcesses()
{
  fake::listWorks = false;
  kit::logLines().clear();
  CHECK(getRunningUSVFSProcesses().empty());
  CHECK(kit::logHas("failed to get usvfs process list"));
  fake::listWorks = true;

  fake::pids.clear();
  CHECK(getRunningUSVFSProcesses().empty());

  DWORD childId = 0;
  HANDLE child  = startChild(childId);
  CHECK(child != nullptr);

  // this process is left out, and one that can't be opened (no process has this id)
  fake::pids = {::GetCurrentProcessId(), 0xFFFFFFF1u, childId};
  const auto handles = getRunningUSVFSProcesses();
  CHECK(handles.size() == 1);
  CHECK(kit::logHas("failed to open usvfs process 4294967281"));
  if (handles.size() == 1) {
    CHECK(::GetProcessId(handles[0]) == childId);
    // the rights the callers need: waiting, the exit code, ending it
    CHECK(::WaitForSingleObject(handles[0], 0) == WAIT_TIMEOUT);
    CHECK(::TerminateProcess(handles[0], 7) != FALSE);
    CHECK(::WaitForSingleObject(handles[0], 5000) == WAIT_OBJECT_0);
    DWORD code = 0;
    CHECK(::GetExitCodeProcess(handles[0], &code) != FALSE && code == 7);
    ::CloseHandle(handles[0]);
  }
  if (child != nullptr) {
    ::TerminateProcess(child, 1);
    ::CloseHandle(child);
  }
  fake::pids.clear();
}
}  // namespace

int main(int argc, char** argv)
{
  if (argc > 1 && std::strcmp(argv[1], "--child") == 0) {
    ::Sleep(30000);
    return 0;
  }

  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("usvfsconnector_test");

  g_root = kit::scratch("usvfsconnector");
  QDir().mkpath(g_root + "/data/logs");
  qApp->setProperty("dataPath", g_root + "/data");
  qApp->setProperty("revampedBuild", "build 1");

  testNames();
  testLevels();
  testStartAndStop();
  QDir(g_root + "/data/logs").removeRecursively();
  QDir().mkpath(g_root + "/data/logs");
  testParams();
  testMapping();
  testThirdPartyUsvfs();
  testCancel();
  testCancel(true);
  testSecondStart();
  testProcesses();

  QDir(g_root).removeRecursively();
  return kit::finish("usvfsconnector_test");
}

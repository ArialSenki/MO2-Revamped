// MO2 Revamped: tests for main.cpp (not shipped): the order of a start and every way out of
// it (the command line, the single-instance lock, another Mod Organizer already open and
// its window brought to the front, restarts and the hand-off to another copy), the startup
// and memory diagnostic logs, their rotation, and the crash handlers.
//
// main.cpp is part of this translation unit, with its main() renamed: what it starts is the
// stand-ins of main_fakes.h, uibase is real. The logs go beside the exe (it has a folder of
// its own) and to a temp folder of the test's (TEMP is moved there). The processes it
// starts are this exe again (MO2R_MAIN_CHILD), and a copy of it named ModOrganizer.exe that
// only shows a window. Those windows are searched for among the desktop's, so that part
// runs on the private desktop only; nothing here touches a real Mod Organizer.
// Build and run: coverage.ps1 -Only organizer -OnlyTests main_test
#include "main_fakes.h"

#define main mo2rMain
#include "main.cpp"
#undef main

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QDirIterator>
#include <QThread>

#include <crtdbg.h>

using namespace start_fakes;

// ---------------------------------------------------------------- stand-ins

namespace
{
QString g_restartExecutable;
QStringList g_languages;
}  // namespace

QString RestartExecutable()
{
  return g_restartExecutable;
}

void InstallLanguageTranslators(const QString& language)
{
  g_languages << language;
}

namespace MOShared
{
void SetThisThreadName(const QString& name)
{
  note("thread " + name);
}
}  // namespace MOShared

void initLogging()
{
  note("logging");
  kit::captureLog("main_test");
}

namespace QuickUi
{
void initialize()
{
  note("quick.initialize");
}
}  // namespace QuickUi

namespace
{
QString g_root;
QString g_logs;  // beside the exe
QString g_temp;  // the TEMP of the test
QString g_exe;

int called(const QString& start)
{
  int n = 0;
  for (const auto& c : std::as_const(calls)) {
    if (c.startsWith(start)) {
      ++n;
    }
  }
  return n;
}

void environment(const wchar_t* name, const wchar_t* value)
{
  ::SetEnvironmentVariableW(name, value);
}

void diagnostics(bool on)
{
  InterlockedExchange(&g_revampedDiagnosticsEnabled, on ? 1 : 0);
}

QByteArray startupLog()
{
  return kit::read(g_logs + "/startup_diagnostics.log");
}

QByteArray memoryLog()
{
  return kit::read(g_logs + "/memory_diagnostics.log");
}

void clearLogs()
{
  QFile::remove(g_logs + "/startup_diagnostics.log");
  QFile::remove(g_logs + "/memory_diagnostics.log");
  QFile::remove(g_temp + "/ModOrganizer-startup_diagnostics.log");
  QFile::remove(g_temp + "/ModOrganizer-memory_diagnostics.log");
}

void reset()
{
  calls.clear();
  wine = false;
  early.reset();
  postApplication.reset();
  postMultiProcess.reset();
  postOrganizer.reset();
  multiple = pick = forwards = false;
  instance.reset();
  profile.reset();
  lockFails = ephemeral = false;
  setups.clear();
  runResult.reset();
  setupThrows      = 0;
  onApplication    = {};
  onApplicationEnd = {};
  overridden.reset();
  eldenRingOnly = false;
  scale         = 100;
  greyscale     = false;
  language.clear();
  g_restartExecutable.clear();
  g_languages.clear();
}

// ---------------------------------------------------------------- processes of the test

// what a child of MO2R_MAIN_CHILD wrote: its command line and its folder
QString childReport(int ms = 15000)
{
  const QString path = g_root + "/child.txt";
  QElapsedTimer waited;
  waited.start();
  while (waited.elapsed() < ms) {
    const QString text = QString::fromUtf8(kit::read(path));
    if (text.endsWith("\nend\n")) {
      QFile::remove(path);
      return text;
    }
    ::Sleep(20);
  }
  return {};
}

// runs this exe with arguments and waits for it; its exit code
DWORD runSelf(const QString& arguments)
{
  std::wstring line = (QString("\"%1\" %2").arg(g_exe, arguments)).toStdWString();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                      &si, &pi)) {
    return 0xFFFFFFFF;
  }
  WaitForSingleObject(pi.hProcess, 30000);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code;
}

// a program that only shows a window, named `exe`, until it is told to end
struct WindowProcess
{
  PROCESS_INFORMATION pi{};
  HANDLE ready = nullptr, stop = nullptr;
  QString report;

  WindowProcess(const QString& exe, const QString& title, const QString& mode)
  {
    static int number    = 0;
    const QString suffix = QString("%1-%2").arg(GetCurrentProcessId()).arg(++number);
    ready = CreateEventW(nullptr, TRUE, FALSE,
                         (L"mo2r-main-ready-" + suffix.toStdWString()).c_str());
    stop  = CreateEventW(nullptr, TRUE, FALSE,
                         (L"mo2r-main-stop-" + suffix.toStdWString()).c_str());
    report            = g_root + "/window-" + suffix + ".txt";
    std::wstring line = QString("\"%1\" --window \"%2\" %3 %4 \"%5\"")
                            .arg(exe, title, mode, suffix, report)
                            .toStdWString();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi)) {
      WaitForSingleObject(ready, 15000);
    }
  }

  // ends the program; what it saw happen to its window
  QString end()
  {
    SetEvent(stop);
    WaitForSingleObject(pi.hProcess, 15000);
    const QString text = QString::fromUtf8(kit::read(report));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    pi = {};
    CloseHandle(ready);
    CloseHandle(stop);
    ready = stop = nullptr;
    return text;
  }

  ~WindowProcess()
  {
    if (pi.hProcess) {
      end();
    }
  }
};

int windowChild(const wchar_t* title, const std::wstring& mode, const std::wstring& suffix,
                const wchar_t* report)
{
  HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, (L"mo2r-main-ready-" + suffix).c_str());
  HANDLE stop  = OpenEventW(SYNCHRONIZE, FALSE, (L"mo2r-main-stop-" + suffix).c_str());
  WNDCLASSW wc{};
  wc.lpfnWndProc   = DefWindowProcW;
  wc.hInstance     = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"mo2r-main-test";
  RegisterClassW(&wc);
  DWORD style  = WS_OVERLAPPEDWINDOW;
  DWORD styles = mode == L"tool" ? WS_EX_TOOLWINDOW : 0;
  HWND window  = CreateWindowExW(styles, wc.lpszClassName, title, style, 10, 10, 300, 200,
                                 nullptr, nullptr, wc.hInstance, nullptr);
  HWND dialog  = nullptr;
  if (mode != L"hidden") {
    ShowWindow(window, mode == L"minimized" ? SW_SHOWMINIMIZED : SW_SHOWNORMAL);
  }
  if (mode == L"dialog" || mode == L"closed-dialog") {
    dialog = CreateWindowExW(0, wc.lpszClassName, L"a dialog", WS_POPUP | WS_CAPTION, 20,
                             20, 100, 80, window, nullptr, wc.hInstance, nullptr);
    ShowWindow(dialog, SW_SHOWNORMAL);
    EnableWindow(window, FALSE);
    SetActiveWindow(dialog);
    if (mode == L"closed-dialog") {
      // still the window's last active popup, but out of sight
      ShowWindow(dialog, SW_HIDE);
    }
  }
  SetEvent(ready);
  while (MsgWaitForMultipleObjects(1, &stop, FALSE, 30000, QS_ALLINPUT) ==
         WAIT_OBJECT_0 + 1) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      DispatchMessageW(&msg);
    }
  }
  QString seen = QString("iconic=%1\n").arg(IsIconic(window) ? 1 : 0);
  kit::write(QString::fromWCharArray(report), seen.toUtf8());
  if (dialog) {
    DestroyWindow(dialog);
  }
  DestroyWindow(window);
  return 0;
}

bool onPrivateDesktop()
{
  wchar_t name[256] = {};
  DWORD needed      = 0;
  GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name,
                            sizeof(name), &needed);
  return _wcsicmp(name, L"Default") != 0;
}

// ---------------------------------------------------------------- the diagnostic logs

void configuration()
{
  const auto configured = [](const wchar_t* value, bool underWine) {
    environment(L"MO2_REVAMPED_DIAGNOSTICS", value);
    wine = underWine;
    diagnostics(false);
    configureDiagnosticsFromEnvironment();
    return diagnosticsEnabled();
  };
  CHECK(configured(L"1", false));
  CHECK(!configured(L"0", false));
  CHECK(!configured(L"10", false));
  CHECK(!configured(nullptr, false));
  CHECK(configured(nullptr, true));
  CHECK(!configured(L"0", true));
  CHECK(configured(L"yes", true));
  environment(L"MO2_REVAMPED_DIAGNOSTICS", nullptr);
  wine = false;
}

void formatting()
{
  char buffer[64] = {};
  size_t length   = 0;
  appendText(buffer, 4, length, "abcdef");
  CHECK(length == 4 && std::string(buffer) == "abcd");
  length = 0;
  appendUnsigned(buffer, sizeof(buffer), length, 0);
  appendUnsigned(buffer, sizeof(buffer), length, 18446744073709551615ull);
  CHECK(std::string(buffer, length) == "018446744073709551615");
  length = 0;
  appendUnsigned(buffer, 2, length, 12345);
  CHECK(std::string(buffer, length) == "12");
  length = 0;
  appendHex(buffer, sizeof(buffer), length, 0xC0000374);
  CHECK(std::string(buffer, length) == "00000000C0000374");
  length = 0;
  appendTimestamp(buffer, sizeof(buffer), length);
  const QString stamp = QString::fromLatin1(buffer, static_cast<int>(length));
  CHECK(QRegularExpression("^utc=\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\d\\.\\d{3}Z\r\n$")
            .match(stamp)
            .hasMatch());
  length = 0;
  appendDecimalField(buffer, sizeof(buffer), length, "n", 7);
  appendHexField(buffer, sizeof(buffer), length, "h", 15);
  CHECK(std::string(buffer, length) == "n=7\r\nh=0x000000000000000F\r\n");

  // the module of an address: its file name only, never its folder
  char details[512] = {};
  length            = 0;
  appendModuleDetails(details, sizeof(details), length, 0);
  appendModuleDetails(details, sizeof(details), length, 16);
  CHECK(length == 0);
  const auto address = reinterpret_cast<uintptr_t>(&formatting);
  appendModuleDetails(details, sizeof(details), length, address);
  const std::string text(details, length);
  CHECK(text.find("exception_module=main_test.exe\r\n") == 0);
  CHECK(text.find("module_base=0x") != std::string::npos);
  CHECK(text.find("module_offset=0x") != std::string::npos);
  CHECK(text.find('\\') == std::string::npos);
  length = 0;
  appendModuleDetails(details, 20, length, address);
  CHECK(length == 20);
}

void rotation()
{
  const std::wstring path = (g_root + "/rotate.log").toStdWString();
  const QString shown     = g_root + "/rotate.log";
  rotateDiagnosticLog(nullptr);
  rotateDiagnosticLog(L"");
  rotateDiagnosticLog(path.c_str());
  CHECK(!QFile::exists(shown + ".old"));
  kit::write(shown, QByteArray(1024 * 1024, 'a'));
  rotateDiagnosticLog(path.c_str());
  CHECK(QFile::exists(shown) && !QFile::exists(shown + ".old"));
  kit::write(shown + ".old", "older");
  kit::write(shown, QByteArray(1024 * 1024 + 1, 'b'));
  rotateDiagnosticLog(path.c_str());
  CHECK(!QFile::exists(shown));
  CHECK(kit::read(shown + ".old").size() == 1024 * 1024 + 1);

  const QString temporary = g_temp + "/ModOrganizer-startup_diagnostics.log";
  kit::write(temporary, QByteArray(2 * 1024 * 1024, 'c'));
  rotateTemporaryDiagnosticLog(L"ModOrganizer-startup_diagnostics.log");
  CHECK(!QFile::exists(temporary) && QFile::exists(temporary + ".old"));
  // a name too long for the path is left alone
  rotateTemporaryDiagnosticLog(std::wstring(2000, L'x').c_str());
}

void paths()
{
  QDir(g_logs).removeRecursively();
  g_memoryDiagnosticPath[0]  = L'\0';
  g_startupDiagnosticPath[0] = L'\0';

  // before the paths are known, the temp folder takes the records
  diagnostics(true);
  clearLogs();
  writeStartupDiagnosticEvent("early");
  writeMemoryDiagnostic(nullptr, "early");
  CHECK(kit::read(g_temp + "/ModOrganizer-startup_diagnostics.log").contains("event=early"));
  CHECK(kit::read(g_temp + "/ModOrganizer-memory_diagnostics.log").contains("stage=early"));

  prepareMemoryDiagnosticPath();
  CHECK(QDir(g_logs).exists());
  CHECK(QString::fromWCharArray(g_memoryDiagnosticPath)
            .endsWith("\\logs\\memory_diagnostics.log"));
  CHECK(QString::fromWCharArray(g_startupDiagnosticPath)
            .endsWith("\\logs\\startup_diagnostics.log"));

  // a log that can't be opened (a folder is in its place): the temp folder again
  clearLogs();
  QDir().mkpath(g_logs + "/startup_diagnostics.log");
  QDir().mkpath(g_logs + "/memory_diagnostics.log");
  writeStartupDiagnosticEvent("blocked");
  writeMemoryDiagnostic(nullptr, "blocked");
  CHECK(kit::read(g_temp + "/ModOrganizer-startup_diagnostics.log").contains("event=blocked"));
  CHECK(kit::read(g_temp + "/ModOrganizer-memory_diagnostics.log").contains("stage=blocked"));

  // neither of the two can be opened: the record is dropped
  clearLogs();
  QDir().mkpath(g_temp + "/ModOrganizer-startup_diagnostics.log");
  QDir().mkpath(g_temp + "/ModOrganizer-memory_diagnostics.log");
  CHECK(openMemoryDiagnosticLog() == INVALID_HANDLE_VALUE);
  CHECK(openStartupDiagnosticLog() == INVALID_HANDLE_VALUE);
  writeStartupDiagnosticEvent("dropped");
  writeMemoryDiagnostic(nullptr, "dropped");
  QDir(g_temp + "/ModOrganizer-startup_diagnostics.log").removeRecursively();
  QDir(g_temp + "/ModOrganizer-memory_diagnostics.log").removeRecursively();
  QDir(g_logs + "/startup_diagnostics.log").removeRecursively();
  QDir(g_logs + "/memory_diagnostics.log").removeRecursively();
}

void records()
{
  clearLogs();
  diagnostics(false);
  writeStartupDiagnosticEvent("off");
  setStartupDiagnosticPhase("off");
  writeMemoryDiagnostic(nullptr, "off");
  CHECK(startupLog().isEmpty() && memoryLog().isEmpty());

  diagnostics(true);
  setStartupDiagnosticPhase(nullptr);
  setStartupDiagnosticPhase("");
  CHECK(startupLog().isEmpty());
  setStartupDiagnosticPhase("phase.one");
  CHECK(startupLog().contains("event=phase.enter\r\nstartup_phase=phase.one\r\n"));
  CHECK(startupLog().contains(
      "process_id=" + QByteArray::number(qulonglong(GetCurrentProcessId()))));
  writeStartupDiagnosticEvent(nullptr);
  CHECK(startupLog().contains("event=unknown"));
  PVOID phase = InterlockedExchangePointer(&g_currentStartupPhase, nullptr);
  writeStartupDiagnosticEvent("nowhere");
  writeMemoryDiagnostic(nullptr, "nowhere");
  CHECK(startupLog().contains("event=nowhere\r\nstartup_phase=unknown"));
  CHECK(memoryLog().contains("stage=nowhere\r\nstartup_phase=unknown"));
  InterlockedExchangePointer(&g_currentStartupPhase, phase);

  // one record at a time: while another is written, this one is dropped
  clearLogs();
  InterlockedExchange(&g_startupDiagnosticWriteLock, 1);
  InterlockedExchange(&g_memoryDiagnosticWriteLock, 1);
  writeStartupDiagnosticEvent("busy");
  writeMemoryDiagnostic(nullptr, "busy");
  CHECK(startupLog().isEmpty() && memoryLog().isEmpty());
  InterlockedExchange(&g_startupDiagnosticWriteLock, 0);
  InterlockedExchange(&g_memoryDiagnosticWriteLock, 0);

  // an exception with its record and context
  EXCEPTION_RECORD record{};
  record.ExceptionCode           = EXCEPTION_ACCESS_VIOLATION;
  record.ExceptionAddress        = reinterpret_cast<PVOID>(&records);
  record.NumberParameters        = 2;
  record.ExceptionInformation[0] = 1;
  record.ExceptionInformation[1] = 0xBEEF;
  CONTEXT context{};
  context.Rip = 0x1234;
  EXCEPTION_POINTERS pointers{&record, &context};
  writeMemoryDiagnostic(&pointers, "test");
  QByteArray log = memoryLog();
  CHECK(log.contains("record=exception\r\nstage=test"));
  CHECK(log.contains("exception_code=0x00000000C0000005"));
  CHECK(log.contains("exception_module=main_test.exe"));
  CHECK(log.contains("access_address=0x000000000000BEEF"));
  CHECK(log.contains("exception_parameter_count=2"));
  CHECK(log.contains("exception_parameter_1=0x000000000000BEEF"));
  CHECK(log.contains("instruction_pointer=0x0000000000001234"));
  CHECK(startupLog().contains("stage=test"));
  // more parameters than names for them
  clearLogs();
  record.ExceptionCode    = 0xE0000001;
  record.NumberParameters = 40;
  EXCEPTION_POINTERS noContext{&record, nullptr};
  writeMemoryDiagnostic(&noContext, "many");
  log = memoryLog();
  CHECK(log.contains("exception_parameter_count=15"));
  CHECK(log.contains("exception_parameter_14=") && !log.contains("access_type"));
  CHECK(!log.contains("instruction_pointer"));
  EXCEPTION_POINTERS empty{nullptr, nullptr};
  writeMemoryDiagnostic(&empty, "empty");
  CHECK(memoryLog().contains("stage=empty"));

  // the first-chance hook notes memory errors only, 32 of them at most
  clearLogs();
  InterlockedExchange(&g_memoryFirstChanceCount, 0);
  CHECK(onFirstChanceMemoryException(nullptr) == EXCEPTION_CONTINUE_SEARCH);
  CHECK(onFirstChanceMemoryException(&empty) == EXCEPTION_CONTINUE_SEARCH);
  record.NumberParameters = 0;
  onFirstChanceMemoryException(&noContext);
  CHECK(memoryLog().isEmpty());
  for (DWORD code : {kStatusHeapCorruption, kStatusStackBufferOverrun,
                     DWORD(EXCEPTION_ACCESS_VIOLATION)}) {
    record.ExceptionCode = code;
    CHECK(onFirstChanceMemoryException(&noContext) == EXCEPTION_CONTINUE_SEARCH);
  }
  CHECK(memoryLog().count("stage=first_chance") == 3);
  for (int i = 0; i < 40; ++i) {
    onFirstChanceMemoryException(&noContext);
  }
  CHECK(memoryLog().count("stage=first_chance") == 32);
}

// ---------------------------------------------------------------- crash handlers

LONG g_previousCalls = 0;
LONG WINAPI previousFilter(EXCEPTION_POINTERS*)
{
  ++g_previousCalls;
  return EXCEPTION_EXECUTE_HANDLER;
}

int g_terminated = 0;
void terminated()
{
  ++g_terminated;
}

// an access violation, caught here: the vectored handler sees it first
void touchNothing()
{
  __try {
    *static_cast<volatile int*>(nullptr) = 1;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void handlers()
{
  diagnostics(true);
  SetUnhandledExceptionFilter(previousFilter);
  g_prevExceptionFilter  = nullptr;
  g_prevTerminateHandler = nullptr;
  std::set_terminate(terminated);
  InterlockedExchange(&g_memoryDiagnosticHandlersInstalled, 0);
  InterlockedExchange(&g_memoryFirstChanceCount, 0);
  g_memoryDiagnosticPath[0] = L'\0';
  setExceptionHandlers();
  CHECK(g_prevExceptionFilter == previousFilter);
  CHECK(g_prevTerminateHandler == &terminated);
  CHECK(g_memoryDiagnosticPath[0] != L'\0');
  setExceptionHandlers();  // once
  CHECK(g_prevExceptionFilter == previousFilter);
  CHECK(std::get_terminate() == &onTerminate);
  clearLogs();
  touchNothing();
  CHECK(memoryLog().contains("stage=first_chance"));

  // a crash: the record, the dump, then whoever was there before
  kit::captureLog("main_test");
  clearLogs();
  EXCEPTION_RECORD record{};
  record.ExceptionCode = 0xE0000002;
  CONTEXT context{};
  EXCEPTION_POINTERS pointers{&record, &context};
  dumps     = 0;
  dumpWorks = true;
  OrganizerCore::s_path.clear();
  CHECK(onUnhandledException(&pointers) == EXCEPTION_EXECUTE_HANDLER);
  CHECK(g_previousCalls == 1 && dumps == 1 && dumpPath.empty());
  CHECK(memoryLog().contains("stage=unhandled"));
  CHECK(kit::logHas("core dump created"));
  diagnostics(false);
  clearLogs();
  dumpWorks             = false;
  OrganizerCore::s_path = L"C:/dumps";
  CHECK(onUnhandledException(nullptr) == EXCEPTION_CONTINUE_SEARCH);
  CHECK(dumps == 2 && dumpPath == L"C:/dumps" && memoryLog().isEmpty());
  CHECK(kit::logHas("core dump failed"));
  // the previous filter being this one: no loop
  g_prevExceptionFilter = onUnhandledException;
  CHECK(onUnhandledException(&pointers) == EXCEPTION_CONTINUE_SEARCH);
  CHECK(g_previousCalls == 1);
  g_prevExceptionFilter = previousFilter;

  // std::terminate: a dump with the thread's stack, then the previous handler
  dumps = 0;
  onTerminate();
  CHECK(dumps == 1 && g_terminated == 1);
  // and without one, the process ends
  CHECK(runSelf("--terminate") == 3);
}

// ---------------------------------------------------------------- the other Mod Organizer

void front()
{
  reset();
  CHECK(onPrivateDesktop());
  if (!onPrivateDesktop()) {
    return;  // cov-exclude: only on the user's own desktop
  }
  kit::captureLog("main_test");
  const QString mo = g_root + "/other/ModOrganizer.exe";
  CHECK(!bringRunningMO2ToFront());
  {
    // other programs, whatever their title; hidden and tool windows
    WindowProcess notMo(g_exe, "Mod Organizer", "shown");
    WindowProcess hidden(mo, "Mod Organizer v2", "hidden");
    WindowProcess tool(mo, "Mod Organizer v2", "tool");
    CHECK(!bringRunningMO2ToFront());
  }
  {
    // before its main window: the setup wizard comes to the front
    WindowProcess wizard(mo, "Create an instance", "shown");
    WindowProcess another(mo, "Choose an instance", "shown");
    CHECK(bringRunningMO2ToFront());
  }
  {
    WindowProcess minimized(mo, "Game - Mod Organizer v2", "minimized");
    CHECK(bringRunningMO2ToFront());
    CHECK(minimized.end().contains("iconic=0"));
  }
  {
    // with a dialog open, the dialog goes in front
    WindowProcess dialog(mo, "Game - Mod Organizer v2", "dialog");
    CHECK(bringRunningMO2ToFront());
  }
  {
    // one that is hidden doesn't
    WindowProcess dialog(mo, "Game - Mod Organizer v2", "closed-dialog");
    CHECK(bringRunningMO2ToFront());
  }
  CHECK(kit::logHas("another Mod Organizer is running"));
}

// ---------------------------------------------------------------- restarting

void freshProcess()
{
  reset();
  // the copy a start hands over to
  g_restartExecutable = QDir::fromNativeSeparators(g_exe);
  overridden          = "Elsewhere";
  CHECK(launchFreshProcessAfterRestart());
  QString report = childReport();
  CHECK(report.contains("main_test.exe\""));
  CHECK(!report.contains("Elsewhere"));
  CHECK(report.contains(QDir::toNativeSeparators(QFileInfo(g_exe).absolutePath()),
                        Qt::CaseInsensitive));
  // this program again, on the instance a shortcut opened
  g_restartExecutable.clear();
  CHECK(launchFreshProcessAfterRestart());
  report = childReport();
  CHECK(report.contains("-i \"Elsewhere\""));
  overridden.reset();
  CHECK(launchFreshProcessAfterRestart());
  CHECK(!childReport().contains("-i"));
  g_restartExecutable = "no-such-program.exe";
  CHECK(!launchFreshProcessAfterRestart());
}

// ---------------------------------------------------------------- a start

std::vector<char*> g_argv;
int g_argc = 1;

int start()
{
  g_argc = 1;
  return run(g_argc, g_argv.data());
}

void startUp()
{
  std::unique_ptr<kit::ButtonClicker> clicker;
  std::vector<QString> titles;
  std::vector<QString> labels;
  const auto answer = [&](const QString& button) {
    onApplication = [&, button] {
      clicker          = std::make_unique<kit::ButtonClicker>();
      clicker->answers = {button};
    };
    onApplicationEnd = [&] {
      titles = clicker->titles;
      labels = clicker->labelTexts;
      clicker.reset();
    };
  };
  diagnostics(true);

  // the command line ends it at once
  reset();
  early = 5;
  CHECK(start() == 5);
  CHECK(called("app.make") == 0 && called("logging") == 0);
  CHECK(startupLog().contains("startup.command_line.early_exit"));

  // the interface size, only while Qt starts; the user's own wins
  environment(L"QT_SCALE_FACTOR", nullptr);
  qunsetenv("QT_SCALE_FACTOR");
  reset();
  scale           = 125;
  postApplication = 4;
  CHECK(start() == 4);
  CHECK(scaleSeen == "1.25");
  CHECK(!qEnvironmentVariableIsSet("QT_SCALE_FACTOR"));
  CHECK(called("quick.initialize") == 1 && called("lock") == 0);
  qputenv("QT_SCALE_FACTOR", "1.1");
  CHECK(start() == 4);
  CHECK(scaleSeen == "1.1" && qgetenv("QT_SCALE_FACTOR") == "1.1");
  qunsetenv("QT_SCALE_FACTOR");
  CHECK((fontStrategy & QFont::NoSubpixelAntialias) == 0);

  // under Wine the web pages run without Chromium's sandbox, unless the user chose
  qunsetenv("QTWEBENGINE_DISABLE_SANDBOX");
  reset();
  wine            = true;
  greyscale       = true;
  postApplication = 0;
  CHECK(start() == 0);
  CHECK(qgetenv("QTWEBENGINE_DISABLE_SANDBOX") == "1");
  CHECK(kit::logHas("running under Wine 9.0-test"));
  CHECK((fontStrategy & QFont::NoSubpixelAntialias) != 0);
  qputenv("QTWEBENGINE_DISABLE_SANDBOX", "0");
  CHECK(start() == 0);
  CHECK(qgetenv("QTWEBENGINE_DISABLE_SANDBOX") == "0");
  qunsetenv("QTWEBENGINE_DISABLE_SANDBOX");

  // the lock can't be checked
  reset();
  lockFails = true;
  answer("OK");
  CHECK(start() == 1);
  CHECK(!labels.empty() && labels[0].contains("no shared memory"));
  CHECK(called("app.firstTimeSetup") == 0);

  // another MO2 has the lock: the command is handed to it
  reset();
  ephemeral = true;
  multiple  = true;
  forwards  = true;
  CHECK(start() == 0);
  CHECK(calls.contains("lock 1") && calls.contains("cl.forward"));
  // or its window comes to the front
  reset();
  ephemeral = true;
  {
    WindowProcess other(g_root + "/other/ModOrganizer.exe", "Mod Organizer", "shown");
    CHECK(start() == 1);
  }
  CHECK(called("app.style") == 0);
  // or, when it has none to show, a message in the last language, else Windows'
  reset();
  ephemeral = true;
  answer("OK");
  CHECK(start() == 1);
  CHECK(calls.contains("app.style dark.qss"));
  CHECK(g_languages == QStringList{"xx_SYSTEM"});
  CHECK(!titles.empty() && titles[0] == "Mod Organizer is already open");
  language = "fr_FR";
  g_languages.clear();
  CHECK(start() == 1);
  CHECK(g_languages == QStringList{"fr_FR"});

  // a command for the first process
  reset();
  postMultiProcess = 6;
  CHECK(start() == 6);
  CHECK(called("app.firstTimeSetup") == 0);

  // a whole start: the instance and profile of the command line, then the window
  reset();
  instance  = "Games";
  profile   = "Survival";
  pick      = true;
  runResult = 7;
  CHECK(start() == 7);
  const QStringList order = {"logging",
                             "app.make",
                             "quick.initialize",
                             "cl.postApplication",
                             "lock 0",
                             "cl.postMultiProcess",
                             "app.firstTimeSetup",
                             "override.instance Games",
                             "override.profile Survival",
                             "app.setup 1",
                             "cl.postOrganizer",
                             "app.run",
                             "app.destroy"};
  int at = -1;
  for (const auto& step : order) {
    const int found = calls.indexOf(step, at + 1);
    CHECK(found > at);
    at = found;
  }
  CHECK(startupLog().contains("application.run.returned"));

  // a command for the core
  reset();
  postOrganizer = 8;
  CHECK(start() == 8);
  CHECK(called("app.run") == 0);

  // setup() fails
  reset();
  setups = {1};
  CHECK(start() == 1);
  CHECK(called("app.run") == 0);

  // restarts inside the process: reset, the command line forgotten, the choice asked
  // again after "another instance"
  reset();
  instance = "Games";
  setups   = {ReselectExitCode, RestartExitCode, 0};
  CHECK(start() == 0);
  QStringList setupCalls;
  for (const auto& c : std::as_const(calls)) {
    if (c.startsWith("app.setup")) {
      setupCalls << c;
    }
  }
  CHECK(setupCalls == QStringList{"app.setup 0", "app.setup 1", "app.setup 0"});
  CHECK(called("app.reset") == 2 && called("cl.clear") == 2);
  CHECK(called("override.instance") == 1);
  // an Elden Ring copy has no other instance: it closes
  reset();
  eldenRingOnly = true;
  setups        = {ReselectExitCode};
  CHECK(start() == 0);
  CHECK(called("app.reset") == 0 && called("app.run") == 0);

  // errors that reach the top
  reset();
  setupThrows = 1;
  answer("OK");
  CHECK(start() == 1);
  CHECK(!labels.empty() && labels[0].contains("setup broke"));
  reset();
  setupThrows = 2;
  int thrown  = 0;
  try {
    start();
  } catch (int e) {
    thrown = e;
  }
  CHECK(thrown == 42);
  CHECK(startupLog().contains("startup.unknown_exception"));

  // the window asks for a restart, and a start hands over: a fresh process
  reset();
  runResult = RestartExitCode;
  CHECK(start() == kFreshProcessRestartExitCode);
  reset();
  setups              = {RestartExitCode};
  g_restartExecutable = g_exe;
  CHECK(start() == kFreshProcessRestartExitCode);
  CHECK(called("app.reset") == 0);

  // main(): the code of the run, or the new process started
  reset();
  environment(L"MO2_REVAMPED_DIAGNOSTICS", L"1");
  early  = 3;
  g_argc = 1;
  CHECK(mo2rMain(g_argc, g_argv.data()) == 3);
  CHECK(calls.contains("thread main"));
  reset();
  setups              = {RestartExitCode};
  g_restartExecutable = g_exe;
  CHECK(mo2rMain(g_argc, g_argv.data()) == 0);
  CHECK(!childReport().isEmpty());
  reset();
  setups              = {RestartExitCode};
  g_restartExecutable = g_root + "/missing.exe";
  CHECK(mo2rMain(g_argc, g_argv.data()) == 1);
  environment(L"MO2_REVAMPED_DIAGNOSTICS", nullptr);
}
}  // namespace

int main(int argc, char** argv)
{
  wchar_t path[MAX_PATH * 2] = {};
  GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
  g_exe = QString::fromWCharArray(path);

  // the programs this test starts
  int wargc    = 0;
  LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &wargc);
  if (wargc > 5 && wcscmp(wide[1], L"--window") == 0) {
    return windowChild(wide[2], wide[3], wide[4], wide[5]);
  }
  if (wargc > 1 && wcscmp(wide[1], L"--terminate") == 0) {
    // without a previous handler, onTerminate() aborts: quietly here
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    g_prevTerminateHandler = nullptr;
    onTerminate();
    return 0;  // cov-exclude: onTerminate() doesn't come back
  }
  char* marker = nullptr;
  size_t size  = 0;
  if (_dupenv_s(&marker, &size, "MO2R_MAIN_CHILD") == 0 && marker != nullptr &&
      (wargc == 1 || wcscmp(wide[1], L"-i") == 0)) {
    wchar_t cwd[MAX_PATH * 2] = {};
    GetCurrentDirectoryW(MAX_PATH * 2, cwd);
    const QString report = QString::fromWCharArray(GetCommandLineW()) + "\n" +
                           QString::fromWCharArray(cwd) + "\nend\n";
    kit::write(QString::fromLocal8Bit(marker) + "/child.txt", report.toUtf8());
    free(marker);
    return 0;
  }
  free(marker);

  kit::redirect(argc, argv);
  g_root = kit::scratch("main");
  g_temp = g_root + "/temp";
  g_logs = QFileInfo(g_exe).absolutePath() + "/logs";
  QDir().mkpath(g_temp);
  g_temp = QDir::toNativeSeparators(g_temp);
  environment(L"TMP", g_temp.toStdWString().c_str());
  environment(L"TEMP", g_temp.toStdWString().c_str());
  _putenv_s("MO2R_MAIN_CHILD", g_root.toLocal8Bit().constData());
  // a copy of this program that stands in for another Mod Organizer
  QDir().mkpath(g_root + "/other");
  QFile::copy(g_exe, g_root + "/other/ModOrganizer.exe");
  g_argv = {argv[0], nullptr};
  kit::captureLog("main_test");

  configuration();
  formatting();
  rotation();
  paths();
  records();
  handlers();
  front();
  freshProcess();
  startUp();

  diagnostics(false);
  QDir(g_logs).removeRecursively();
  return kit::finish("main_test");
}

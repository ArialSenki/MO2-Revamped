#include "commandline.h"
#include <QApplication>
#include <QFont>
#include "env.h"
#include "instancemanager.h"
#include "../../revamped/wine/protonprefix.h"
#include "loglist.h"
#include "moapplication.h"
#include "quickui.h"
#include "multiprocess.h"
#include "organizercore.h"
#include "shared/util.h"
#include "startupdiagnostics.h"
#include "thread_utils.h"
#include <log.h>
#include <report.h>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>
#include <windows.h>

#include "fluentdialogs.h"
#include <QPushButton>
#include <psapi.h>

#include "../../revamped/wine/winefonts.h"

using namespace MOBase;

thread_local LPTOP_LEVEL_EXCEPTION_FILTER g_prevExceptionFilter = nullptr;
thread_local std::terminate_handler g_prevTerminateHandler      = nullptr;

namespace
{

constexpr DWORD kStatusHeapCorruption     = 0xC0000374;
constexpr DWORD kStatusStackBufferOverrun = 0xC0000409;
constexpr size_t kDiagnosticPathCapacity  = 1024;
constexpr int kFreshProcessRestartExitCode = 0x4D4F3252;
constexpr const char* kExceptionParameterNames[] = {
    "exception_parameter_0",  "exception_parameter_1",
    "exception_parameter_2",  "exception_parameter_3",
    "exception_parameter_4",  "exception_parameter_5",
    "exception_parameter_6",  "exception_parameter_7",
    "exception_parameter_8",  "exception_parameter_9",
    "exception_parameter_10", "exception_parameter_11",
    "exception_parameter_12", "exception_parameter_13",
    "exception_parameter_14"};

wchar_t g_memoryDiagnosticPath[kDiagnosticPathCapacity] = {};
wchar_t g_startupDiagnosticPath[kDiagnosticPathCapacity] = {};
volatile LONG g_memoryDiagnosticWriteLock                 = 0;
volatile LONG g_startupDiagnosticWriteLock                = 0;
volatile LONG g_memoryDiagnosticHandlersInstalled         = 0;
volatile LONG g_memoryFirstChanceCount                     = 0;
volatile LONG g_revampedDiagnosticsEnabled                 = 0;
volatile LONG g_flushStartupEvents                         = 1;
PVOID volatile g_currentStartupPhase = const_cast<char*>("process.start");

bool diagnosticsEnabled() noexcept
{
  return InterlockedCompareExchange(&g_revampedDiagnosticsEnabled, 0, 0) != 0;
}

void configureDiagnosticsFromEnvironment() noexcept
{
  wchar_t value[2] = {};
  const DWORD length = GetEnvironmentVariableW(
      L"MO2_REVAMPED_DIAGNOSTICS", value, static_cast<DWORD>(std::size(value)));
  bool enabled = length == 1 && value[0] == L'1';
  // MO2 Revamped: under Wine and Proton (Linux, Steam Deck) on unless set to 0.
  // Reports from there often had no file at all: MO2 had stopped before its
  // log, which only starts once an instance is open. logs\startup_diagnostics.log
  // next to ModOrganizer.exe (or in %TEMP%) then says how far it got
  if (!enabled && !(length == 1 && value[0] == L'0') && env::runningUnderWine()) {
    enabled = true;
    // Automatic Wine diagnostics are breadcrumbs, not a transaction. A
    // synchronous flush at every phase can stall a Proton prefix hand-off
    // behind unrelated I/O. Explicit diagnostics and crash records still sync.
    InterlockedExchange(&g_flushStartupEvents, 0);
  }
  InterlockedExchange(&g_revampedDiagnosticsEnabled, enabled ? 1 : 0);
}

void appendText(char* buffer, size_t capacity, size_t& length,
                const char* text) noexcept
{
  while (*text != '\0' && length < capacity) {
    buffer[length++] = *text++;
  }
}

void appendUnsigned(char* buffer, size_t capacity, size_t& length,
                    unsigned long long value) noexcept
{
  char digits[24];
  size_t count = 0;
  do {
    digits[count++] = static_cast<char>('0' + (value % 10));
    value /= 10;
  } while (value != 0 && count < sizeof(digits));

  while (count > 0 && length < capacity) {
    buffer[length++] = digits[--count];
  }
}

void appendHex(char* buffer, size_t capacity, size_t& length,
               unsigned long long value) noexcept
{
  static constexpr char digits[] = "0123456789ABCDEF";
  for (int shift = 60; shift >= 0 && length < capacity; shift -= 4) {
    buffer[length++] = digits[(value >> shift) & 0x0F];
  }
}

void appendTimestamp(char* buffer, size_t capacity, size_t& length) noexcept
{
  SYSTEMTIME time = {};
  GetSystemTime(&time);
  appendText(buffer, capacity, length, "utc=");
  appendUnsigned(buffer, capacity, length, time.wYear);
  appendText(buffer, capacity, length, "-");
  if (time.wMonth < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wMonth);
  appendText(buffer, capacity, length, "-");
  if (time.wDay < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wDay);
  appendText(buffer, capacity, length, "T");
  if (time.wHour < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wHour);
  appendText(buffer, capacity, length, ":");
  if (time.wMinute < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wMinute);
  appendText(buffer, capacity, length, ":");
  if (time.wSecond < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wSecond);
  appendText(buffer, capacity, length, ".");
  if (time.wMilliseconds < 100) appendText(buffer, capacity, length, "0");
  if (time.wMilliseconds < 10) appendText(buffer, capacity, length, "0");
  appendUnsigned(buffer, capacity, length, time.wMilliseconds);
  appendText(buffer, capacity, length, "Z\r\n");
}

void appendHexField(char* buffer, size_t capacity, size_t& length,
                    const char* name, unsigned long long value) noexcept
{
  appendText(buffer, capacity, length, name);
  appendText(buffer, capacity, length, "=0x");
  appendHex(buffer, capacity, length, value);
  appendText(buffer, capacity, length, "\r\n");
}

void appendDecimalField(char* buffer, size_t capacity, size_t& length,
                        const char* name, unsigned long long value) noexcept
{
  appendText(buffer, capacity, length, name);
  appendText(buffer, capacity, length, "=");
  appendUnsigned(buffer, capacity, length, value);
  appendText(buffer, capacity, length, "\r\n");
}

void appendModuleDetails(char* buffer, size_t capacity, size_t& length,
                         uintptr_t address) noexcept
{
  HMODULE module = nullptr;
  if (address == 0 ||
      !GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          reinterpret_cast<LPCWSTR>(address), &module)) {
    return;
  }

  wchar_t modulePath[kDiagnosticPathCapacity] = {};
  const DWORD pathLength =
      GetModuleFileNameW(module, modulePath, static_cast<DWORD>(std::size(modulePath)));
  if (pathLength == 0 || pathLength >= std::size(modulePath)) {
    return;  // cov-exclude: only a module whose path has 1023 characters or more
  }

  // MO2 Revamped: the file name only: the folder can hold the user's name
  // (C:\Users\<name>\...), and this log is sent with bug reports
  DWORD nameStart = 0;
  for (DWORD i = 0; i < pathLength; ++i) {
    if (modulePath[i] == L'\\' || modulePath[i] == L'/') {
      nameStart = i + 1;
    }
  }
  char utf8Path[kDiagnosticPathCapacity * 4] = {};
  const int utf8Length = WideCharToMultiByte(
      CP_UTF8, 0, modulePath + nameStart, static_cast<int>(pathLength - nameStart), utf8Path,
      static_cast<int>(sizeof(utf8Path) - 1), nullptr, nullptr);
  if (utf8Length <= 0) {
    return;  // cov-exclude: a file name converts to UTF-8 into a buffer four times its size
  }

  appendText(buffer, capacity, length, "exception_module=");
  for (int i = 0; i < utf8Length && length < capacity; ++i) {
    buffer[length++] = utf8Path[i];
  }
  appendText(buffer, capacity, length, "\r\n");
  appendHexField(buffer, capacity, length, "module_base",
                 reinterpret_cast<uintptr_t>(module));
  appendHexField(buffer, capacity, length, "module_offset",
                 address - reinterpret_cast<uintptr_t>(module));
}

// MO2 Revamped: on by itself under Wine, the logs grow with every start. Past
// 1 MiB the log becomes <name>.old (replacing an older one) and a new one
// starts: the run that made it big stays there to be sent
void rotateDiagnosticLog(const wchar_t* path) noexcept
{
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (path == nullptr || path[0] == L'\0' ||
      !GetFileAttributesExW(path, GetFileExInfoStandard, &data) ||
      (data.nFileSizeHigh == 0 && data.nFileSizeLow <= 1024 * 1024)) {
    return;
  }
  wchar_t old[kDiagnosticPathCapacity + 8] = {};
  size_t length = 0;
  while (path[length] != L'\0' && length < kDiagnosticPathCapacity) {
    old[length] = path[length];
    ++length;
  }
  const wchar_t suffix[] = L".old";
  CopyMemory(old + length, suffix, sizeof(suffix));
  MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
}

void rotateTemporaryDiagnosticLog(const wchar_t* fileName) noexcept
{
  wchar_t path[kDiagnosticPathCapacity] = {};
  const DWORD length = GetTempPathW(static_cast<DWORD>(std::size(path)), path);
  size_t nameLength  = 0;
  while (fileName[nameLength] != L'\0') {
    ++nameLength;
  }
  if (length == 0 || length + nameLength + 1 >= std::size(path)) {
    return;
  }
  CopyMemory(path + length, fileName, (nameLength + 1) * sizeof(wchar_t));
  rotateDiagnosticLog(path);
}

void prepareMemoryDiagnosticPath() noexcept
{
  wchar_t executablePath[kDiagnosticPathCapacity] = {};
  const DWORD pathLength = GetModuleFileNameW(
      nullptr, executablePath, static_cast<DWORD>(std::size(executablePath)));
  if (pathLength == 0 || pathLength >= std::size(executablePath)) {
    return;  // cov-exclude: only a program whose path has 1023 characters or more
  }

  size_t directoryLength = pathLength;
  while (directoryLength > 0 && executablePath[directoryLength - 1] != L'\\' &&
         executablePath[directoryLength - 1] != L'/') {
    --directoryLength;
  }
  if (directoryLength == 0 || directoryLength + 32 >= std::size(executablePath)) {
    return;  // cov-exclude: the program's path always has a folder, far shorter than 1024 characters
  }

  executablePath[directoryLength] = L'\0';
  const wchar_t logDirectory[] = L"logs";
  const size_t logDirectoryLength = std::size(logDirectory) - 1;
  CopyMemory(executablePath + directoryLength, logDirectory,
             sizeof(logDirectory));
  CreateDirectoryW(executablePath, nullptr);

  const wchar_t memoryLogFile[] = L"\\memory_diagnostics.log";
  const wchar_t startupLogFile[] = L"\\startup_diagnostics.log";
  const size_t currentLength = directoryLength + logDirectoryLength;
  if (currentLength + std::size(memoryLogFile) >= std::size(g_memoryDiagnosticPath) ||
      currentLength + std::size(startupLogFile) >= std::size(g_startupDiagnosticPath)) {
    return;  // cov-exclude: only a program folder within 30 characters of the 1024 limit
  }

  CopyMemory(g_memoryDiagnosticPath, executablePath,
             currentLength * sizeof(wchar_t));
  CopyMemory(g_memoryDiagnosticPath + currentLength, memoryLogFile,
             sizeof(memoryLogFile));
  CopyMemory(g_startupDiagnosticPath, executablePath,
             currentLength * sizeof(wchar_t));
  CopyMemory(g_startupDiagnosticPath + currentLength, startupLogFile,
             sizeof(startupLogFile));

  rotateDiagnosticLog(g_memoryDiagnosticPath);
  rotateDiagnosticLog(g_startupDiagnosticPath);
  rotateTemporaryDiagnosticLog(L"ModOrganizer-memory_diagnostics.log");
  rotateTemporaryDiagnosticLog(L"ModOrganizer-startup_diagnostics.log");
}

HANDLE openMemoryDiagnosticLog() noexcept
{
  if (g_memoryDiagnosticPath[0] != L'\0') {
    HANDLE file = CreateFileW(g_memoryDiagnosticPath, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      return file;
    }
  }

  wchar_t temporaryPath[kDiagnosticPathCapacity] = {};
  const DWORD pathLength = GetTempPathW(
      static_cast<DWORD>(std::size(temporaryPath)), temporaryPath);
  const wchar_t fileName[] = L"ModOrganizer-memory_diagnostics.log";
  if (pathLength == 0 || pathLength + std::size(fileName) >= std::size(temporaryPath)) {
    return INVALID_HANDLE_VALUE;  // cov-exclude: GetTempPathW gives at most MAX_PATH+1 characters
  }
  CopyMemory(temporaryPath + pathLength, fileName, sizeof(fileName));
  return CreateFileW(temporaryPath, FILE_APPEND_DATA,
                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                     nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

HANDLE openStartupDiagnosticLog() noexcept
{
  if (g_startupDiagnosticPath[0] != L'\0') {
    HANDLE file = CreateFileW(g_startupDiagnosticPath, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      return file;
    }
  }

  wchar_t temporaryPath[kDiagnosticPathCapacity] = {};
  const DWORD pathLength = GetTempPathW(
      static_cast<DWORD>(std::size(temporaryPath)), temporaryPath);
  const wchar_t fileName[] = L"ModOrganizer-startup_diagnostics.log";
  if (pathLength == 0 || pathLength + std::size(fileName) >= std::size(temporaryPath)) {
    return INVALID_HANDLE_VALUE;  // cov-exclude: GetTempPathW gives at most MAX_PATH+1 characters
  }
  CopyMemory(temporaryPath + pathLength, fileName, sizeof(fileName));
  return CreateFileW(temporaryPath, FILE_APPEND_DATA,
                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                     nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// never inlined: its 8 KB buffer is reserved on entry, and a crash handler
// that does so with diagnostics off has no stack left after a stack overflow
// to write the dump
__declspec(noinline) void writeMemoryDiagnostic(_EXCEPTION_POINTERS* exceptionInfo,
                                                const char* stage) noexcept
{
  if (!diagnosticsEnabled()) {
    return;
  }

  if (InterlockedCompareExchange(&g_memoryDiagnosticWriteLock, 1, 0) != 0) {
    return;
  }

  char line[8192] = {};
  size_t length   = 0;
  appendTimestamp(line, sizeof(line), length);
  appendText(line, sizeof(line), length, "record=exception\r\nstage=");
  appendText(line, sizeof(line), length, stage);
  appendText(line, sizeof(line), length, "\r\n");
  appendText(line, sizeof(line), length, "startup_phase=");
  const auto* phase = static_cast<const char*>(
      InterlockedCompareExchangePointer(&g_currentStartupPhase, nullptr, nullptr));
  appendText(line, sizeof(line), length,
             phase != nullptr ? phase : "unknown");
  appendText(line, sizeof(line), length, "\r\n");
  appendDecimalField(line, sizeof(line), length, "process_id", GetCurrentProcessId());
  appendDecimalField(line, sizeof(line), length, "thread_id", GetCurrentThreadId());
  appendDecimalField(line, sizeof(line), length, "first_chance_exception_count",
                     InterlockedCompareExchange(&g_memoryFirstChanceCount, 0, 0));

  const EXCEPTION_RECORD* record =
      exceptionInfo != nullptr ? exceptionInfo->ExceptionRecord : nullptr;
  const CONTEXT* context =
      exceptionInfo != nullptr ? exceptionInfo->ContextRecord : nullptr;
  if (record != nullptr) {
    appendHexField(line, sizeof(line), length, "exception_code",
                   record->ExceptionCode);
    appendHexField(line, sizeof(line), length, "exception_flags",
                   record->ExceptionFlags);
    appendHexField(line, sizeof(line), length, "exception_address",
                   reinterpret_cast<uintptr_t>(record->ExceptionAddress));
    appendModuleDetails(line, sizeof(line), length,
                        reinterpret_cast<uintptr_t>(record->ExceptionAddress));
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        record->NumberParameters >= 2) {
      appendHexField(line, sizeof(line), length, "access_type",
                     record->ExceptionInformation[0]);
      appendHexField(line, sizeof(line), length, "access_address",
                     record->ExceptionInformation[1]);
    }
    const ULONG parameterCount =
        (record->NumberParameters < std::size(kExceptionParameterNames))
            ? record->NumberParameters
            : static_cast<ULONG>(std::size(kExceptionParameterNames));
    appendDecimalField(line, sizeof(line), length, "exception_parameter_count",
                       parameterCount);
    for (ULONG index = 0; index < parameterCount; ++index) {
      appendHexField(line, sizeof(line), length,
                     kExceptionParameterNames[index],
                     record->ExceptionInformation[index]);
    }
  }

  if (context != nullptr) {
#if defined(_M_X64)
    appendHexField(line, sizeof(line), length, "instruction_pointer", context->Rip);
    appendHexField(line, sizeof(line), length, "stack_pointer", context->Rsp);
    appendHexField(line, sizeof(line), length, "frame_pointer", context->Rbp);
    appendHexField(line, sizeof(line), length, "rax", context->Rax);
    appendHexField(line, sizeof(line), length, "rbx", context->Rbx);
    appendHexField(line, sizeof(line), length, "rcx", context->Rcx);
    appendHexField(line, sizeof(line), length, "rdx", context->Rdx);
    appendHexField(line, sizeof(line), length, "rsi", context->Rsi);
    appendHexField(line, sizeof(line), length, "rdi", context->Rdi);
    appendHexField(line, sizeof(line), length, "r8", context->R8);
    appendHexField(line, sizeof(line), length, "r9", context->R9);
    appendHexField(line, sizeof(line), length, "r10", context->R10);
    appendHexField(line, sizeof(line), length, "r11", context->R11);
    appendHexField(line, sizeof(line), length, "r12", context->R12);
    appendHexField(line, sizeof(line), length, "r13", context->R13);
    appendHexField(line, sizeof(line), length, "r14", context->R14);
    appendHexField(line, sizeof(line), length, "r15", context->R15);
    appendHexField(line, sizeof(line), length, "eflags", context->EFlags);
#elif defined(_M_IX86)
    appendHexField(line, sizeof(line), length, "instruction_pointer", context->Eip);
    appendHexField(line, sizeof(line), length, "stack_pointer", context->Esp);
    appendHexField(line, sizeof(line), length, "frame_pointer", context->Ebp);
#endif
  }
  appendText(line, sizeof(line), length, "\r\n");

  const HANDLE file = openMemoryDiagnosticLog();
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
    FlushFileBuffers(file);
    CloseHandle(file);
  }

  const HANDLE startupFile = openStartupDiagnosticLog();
  if (startupFile != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(startupFile, line, static_cast<DWORD>(length), &written, nullptr);
    FlushFileBuffers(startupFile);
    CloseHandle(startupFile);
  }

  InterlockedExchange(&g_memoryDiagnosticWriteLock, 0);
}

bool launchFreshProcessAfterRestart()
{
  std::wstring executable =
      RestartExecutable().replace(QLatin1Char('/'), QLatin1Char('\\')).toStdWString();
  if (executable.empty()) {
    std::vector<wchar_t> modulePath(32768, L'\0');
    const DWORD modulePathLength = GetModuleFileNameW(
        nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));
    if (modulePathLength == 0 || modulePathLength >= modulePath.size()) {
      return false;  // cov-exclude: the running program's path fits Windows' longest
    }
    executable.assign(modulePath.data(), modulePathLength);
  }
  std::wstring commandLine = L"\"" + executable + L"\"";
  // a restart stays on the instance a desktop shortcut opened; the saved one is
  // another
  if (RestartExecutable().isEmpty()) {
    if (const auto instance = InstanceManager::singleton().overriddenInstance()) {
      commandLine += L" -i \"" + instance->toStdWString() + L"\"";
    }
  }
  std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
  mutableCommandLine.push_back(L'\0');

  const auto separator = executable.find_last_of(L"\\/");
  const std::wstring workingDirectory =
      separator == std::wstring::npos ? std::wstring{}
                                      : executable.substr(0, separator);

  STARTUPINFOW startupInfo{};
  startupInfo.cb = sizeof(startupInfo);
  PROCESS_INFORMATION processInfo{};
  if (!CreateProcessW(executable.c_str(), mutableCommandLine.data(), nullptr,
                      nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, nullptr,
                      workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                      &startupInfo, &processInfo)) {
    return false;
  }

  CloseHandle(processInfo.hThread);
  CloseHandle(processInfo.hProcess);
  return true;
}

LONG CALLBACK onFirstChanceMemoryException(_EXCEPTION_POINTERS* exceptionInfo)
{
  if (exceptionInfo != nullptr && exceptionInfo->ExceptionRecord != nullptr) {
    const DWORD code = exceptionInfo->ExceptionRecord->ExceptionCode;
    if (code == kStatusHeapCorruption || code == kStatusStackBufferOverrun ||
        code == EXCEPTION_ACCESS_VIOLATION) {
      const LONG count = InterlockedIncrement(&g_memoryFirstChanceCount);
      if (count <= 32) {
        writeMemoryDiagnostic(exceptionInfo, "first_chance");
      }
    }
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void setStartupDiagnosticPhase(const char* phase) noexcept
{
  if (diagnosticsEnabled() && phase != nullptr && phase[0] != '\0') {
    InterlockedExchangePointer(&g_currentStartupPhase,
                               const_cast<char*>(phase));
    writeStartupDiagnosticEvent("phase.enter");
  }
}

void writeStartupDiagnosticEvent(const char* event) noexcept
{
  if (!diagnosticsEnabled()) {
    return;
  }

  if (InterlockedCompareExchange(&g_startupDiagnosticWriteLock, 1, 0) != 0) {
    return;
  }

  char line[1024] = {};
  size_t length   = 0;
  appendTimestamp(line, sizeof(line), length);
  appendText(line, sizeof(line), length, "record=event\r\nevent=");
  appendText(line, sizeof(line), length,
             event != nullptr ? event : "unknown");
  appendText(line, sizeof(line), length, "\r\nstartup_phase=");
  const auto* phase = static_cast<const char*>(
      InterlockedCompareExchangePointer(&g_currentStartupPhase, nullptr, nullptr));
  appendText(line, sizeof(line), length,
             phase != nullptr ? phase : "unknown");
  appendText(line, sizeof(line), length, "\r\n");
  appendDecimalField(line, sizeof(line), length, "process_id", GetCurrentProcessId());
  appendDecimalField(line, sizeof(line), length, "thread_id", GetCurrentThreadId());
  appendText(line, sizeof(line), length, "\r\n");

  const HANDLE file = openStartupDiagnosticLog();
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
    if (InterlockedCompareExchange(&g_flushStartupEvents, 0, 0) != 0) {
      FlushFileBuffers(file);
    }
    CloseHandle(file);
  }

  InterlockedExchange(&g_startupDiagnosticWriteLock, 0);
}

int run(int argc, char* argv[]);

// MO2 Revamped: the main window of the Mod Organizer that holds the
// single-instance lock (this one or the original), restored and brought to
// the front; false when none is found
static bool bringRunningMO2ToFront()
{
  struct Search
  {
    DWORD self;
    HWND found = nullptr;
    // before the main window: the instance dialogs, the setup wizard
    HWND other = nullptr;
  } search{GetCurrentProcessId()};

  EnumWindows(
      [](HWND window, LPARAM param) -> BOOL {
        auto* search = reinterpret_cast<Search*>(param);
        DWORD pid    = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid == search->self || GetWindow(window, GW_OWNER) != nullptr ||
            !IsWindowVisible(window) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
          return TRUE;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (process == nullptr) {
          return TRUE;  // cov-exclude: a window of a protected process, or of one that just ended
        }
        wchar_t path[MAX_PATH * 2]{};
        DWORD size      = static_cast<DWORD>(std::size(path));
        const bool read = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
        CloseHandle(process);
        if (!read) {
          return TRUE;  // cov-exclude: the process ended right after it was opened
        }
        const std::wstring exe(path, size);
        const auto slash = exe.find_last_of(L"\\/");
        const std::wstring name = slash == std::wstring::npos ? exe : exe.substr(slash + 1);
        if (_wcsicmp(name.c_str(), L"ModOrganizer.exe") != 0) {
          return TRUE;
        }
        // its main window has "Mod Organizer" in the title
        wchar_t title[512]{};
        GetWindowTextW(window, title, static_cast<int>(std::size(title)));
        if (wcsstr(title, L"Mod Organizer") == nullptr) {
          if (search->other == nullptr) {
            search->other = window;
          }
          return TRUE;
        }
        search->found = window;
        return FALSE;
      },
      reinterpret_cast<LPARAM>(&search));

  if (search.found == nullptr) {
    search.found = search.other;
  }
  if (search.found == nullptr) {
    return false;
  }
  if (IsIconic(search.found)) {
    ShowWindow(search.found, SW_RESTORE);
  }
  // with a dialog open the main window is disabled: the dialog goes in front
  HWND front = GetLastActivePopup(search.found);
  if (front == nullptr || !IsWindowVisible(front)) {
    front = search.found;
  }
  // started by the user, this process may give the front to another one
  SetForegroundWindow(front);
  log::debug("another Mod Organizer is running; brought its window to the front");
  return true;
}

int main(int argc, char* argv[])
{
  MOShared::SetThisThreadName("main");
  configureDiagnosticsFromEnvironment();
  // crash dumps for everyone; the detailed memory hooks only with diagnostics
  setExceptionHandlers();
  setStartupDiagnosticPhase("process.main.entry");
  writeStartupDiagnosticEvent("process.start");

  const int r = run(argc, argv);

  if (r == kFreshProcessRestartExitCode) {
    if (launchFreshProcessAfterRestart()) {
      return 0;
    }

    std::cerr << "Mod Organizer could not reopen after changing instances. Win32 error: "
              << GetLastError() << '\n';
    return 1;
  }

  std::cout << "mod organizer done\n";
  return r;
}

int run(int argc, char* argv[])
{
  MOShared::SetThisThreadName("main");
  setStartupDiagnosticPhase("startup.command_line");
  writeStartupDiagnosticEvent("startup.run.begin");

  cl::CommandLine cl;
  setStartupDiagnosticPhase("startup.command_line.process");
  if (auto r = cl.process(GetCommandLineW())) {
    setStartupDiagnosticPhase("startup.command_line.exit");
    writeStartupDiagnosticEvent("startup.command_line.early_exit");
    return *r;
  }

  setStartupDiagnosticPhase("startup.logging.initialize");
  initLogging();

  // must be after logging
  TimeThis tt("main() multiprocess");

  // MO2 Revamped: the interface size chosen in Settings, on top of Windows'
  // own scaling; a QT_SCALE_FACTOR set by the user wins
  bool setScaleFactor = false;
  if (qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR")) {
    const int scale = GlobalSettings::interfaceScaleBeforeApplication();
    if (scale != 100) {
      qputenv("QT_SCALE_FACTOR", QByteArray::number(scale / 100.0, 'f', 2));
      setScaleFactor = true;
    }
  }

  mo2r::wine::QtStartup qtStartup(mo2r::wine::nativeWine());

  // MO2 Revamped: Chromium's sandbox relies on Windows security features Wine
  // doesn't have (Linux, Steam Deck), and QtWebEngine's page process can then
  // fail to start, leaving MO2's web pages (Nexus, LOOT's report) blank. Qt
  // runs it without the sandbox when this is set; a value the user set wins
  if (env::runningUnderWine()) {
    log::info("running under Wine {}", env::wineVersion());
    if (!qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX")) {
      qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1");
    }
    env::fillWineGaps();
  }

  // from MO2 8016e77 (#2283): obsolete Qt::AA_EnableHighDpiScaling removed
  setStartupDiagnosticPhase("startup.qapplication.construct");
  MOApplication app(argc, argv);
  QString protonInstance;
  if (!mo2r::wine::acceptPrefix(protonInstance)) return 1;
  if (!protonInstance.isEmpty()) InstanceManager::singleton().overrideInstance(protonInstance);
  qtStartup.restore();
  writeStartupDiagnosticEvent("startup.qapplication.ready");

  // MO2 Revamped: under Wine, a sans-serif face in place of Segoe UI (Proton's
  // prefix draws "Segoe UI" as Times New Roman); see revamped/wine/winefonts.h
  if (const QString font = mo2r::wine::sansFamily(); !font.isEmpty()) {
    QApplication::setFont(mo2r::wine::textFont(QApplication::font(), font));
    log::debug("under Wine: '{}' in place of Segoe UI", font);  // cov-exclude: only Wine lacks Segoe UI
  }

  // MO2 Revamped: what Qt Quick draws with, before any window (quickui.h)
  QuickUi::initialize();

  // MO2 Revamped: Qt has read it; programs started from here (LOOT, Qt tools)
  // and MO2 itself after a restart mustn't inherit our size as the user's
  if (setScaleFactor) {
    qunsetenv("QT_SCALE_FACTOR");
  }

  // MO2 Revamped: text in grey, without ClearType's coloured edges (OLED)
  if (GlobalSettings::greyscaleText()) {
    QFont font = QApplication::font();
    font.setStyleStrategy(
        QFont::StyleStrategy(font.styleStrategy() | QFont::NoSubpixelAntialias));
    QApplication::setFont(font);
  }

  // check if the command line wants to run something right now
  if (auto r = cl.runPostApplication(app)) {
    setStartupDiagnosticPhase("startup.post_application.exit");
    writeStartupDiagnosticEvent("startup.post_application.early_exit");
    return *r;
  }

  // check if there's another process running
  // MO2 Revamped: an error here was thrown outside any handler, a crash
  std::unique_ptr<MOMultiProcess> multiProcessOwner;
  try {
    multiProcessOwner = std::make_unique<MOMultiProcess>(cl.multiple());
  } catch (const std::exception& e) {
    setStartupDiagnosticPhase("startup.instance_lock.failed");
    writeStartupDiagnosticEvent("startup.instance_lock.failed");
    reportError(QObject::tr("Mod Organizer couldn't check whether another copy is "
                            "already open: %1")
                    .arg(QString::fromUtf8(e.what())));
    return 1;
  }
  MOMultiProcess& multiProcess = *multiProcessOwner;
  writeStartupDiagnosticEvent("startup.instance_lock.ready");

  if (multiProcess.ephemeral()) {
    // this is not the primary process

    if (cl.forwardToPrimary(multiProcess)) {
      // but there's something on the command line that could be forwarded to
      // it, so just exit
      return 0;
    }

    // MO2 Revamped: the MO2 that is open comes to the front, as other
    // Windows programs do when started again; only when it can't be found
    // (still starting, or hidden) is there a message
    if (bringRunningMO2ToFront()) {
      return 1;
    }

    // nothing has set a theme yet this early
    app.setStyleFile(Settings::defaultInterfaceStyleName());
    // nor a language: the last one chosen, as the instance dialogs do
    QString language = GlobalSettings::language();
    if (language.isEmpty()) {
      language = GlobalSettings::systemLanguage();
    }
    InstallLanguageTranslators(language);
    FluentContentDialog notice(
        nullptr, QStringLiteral("AlreadyRunningDialog"),
        QObject::tr("Mod Organizer is already open"),
        QObject::tr("Only one Mod Organizer can run at a time, MO2 Revamped or the original. "
                    "Wait for the other one to finish opening, or close it first."));
    auto* ok = notice.addButton(QObject::tr("OK"), true);
    QObject::connect(ok, &QPushButton::clicked, &notice, &QDialog::accept);
    notice.exec();

    return 1;
  }

  // check if the command line wants to run something right now
  if (auto r = cl.runPostMultiProcess(multiProcess)) {
    setStartupDiagnosticPhase("startup.post_instance.exit");
    writeStartupDiagnosticEvent("startup.post_instance.early_exit");
    return *r;
  }

  tt.stop();

  // stuff that's done only once, even if MO restarts in the loop below
  setStartupDiagnosticPhase("application.first_time_setup");
  app.firstTimeSetup(multiProcess);
  writeStartupDiagnosticEvent("application.first_time_setup.complete");

  // force the "Select instance" dialog on startup, only for first loop or when
  // the current instance cannot be used
  bool pick = cl.pick();

  // MO runs in a loop because it can be restarted in several ways, such as
  // when switching instances or changing some settings
  for (;;) {
    try {
      auto& m = InstanceManager::singleton();

      if (cl.instance()) {
        m.overrideInstance(*cl.instance());
      }

      if (cl.profile()) {
        m.overrideProfile(*cl.profile());
      }

      // set up plugins, OrganizerCore, etc.
      {
        setStartupDiagnosticPhase("application.setup");
        writeStartupDiagnosticEvent("application.setup.begin");
        const auto r = app.setup(multiProcess, pick);
        writeStartupDiagnosticEvent("application.setup.returned");
        if (r == mo2r::wine::prefixTransferred || r == mo2r::wine::instanceCancelled)
          return 0;
        pick         = false;

        if (r == RestartExitCode && !RestartExecutable().isEmpty()) {
          // handing off to another MO2 copy; it needs this process gone
          return kFreshProcessRestartExitCode;
        }

        if (r == ReselectExitCode && InstanceManager::singleton().isEldenRingOnlyPortableMode()) {
          // an isolated copy has one instance: there is nothing else to pick
          return 0;
        }

        if (r == RestartExitCode || r == ReselectExitCode) {
          // resets things when MO is "restarted"
          app.resetForRestart();
          setStartupDiagnosticPhase("application.restart.reset");
          writeStartupDiagnosticEvent("application.restart.reset.complete");

          // don't reprocess command line
          cl.clear();

          if (r == ReselectExitCode) {
            pick = true;
          }

          continue;
        } else if (r != 0) {
          // something failed, quit
          return r;
        }
      }

      // check if the command line wants to run something right now
      if (auto r = cl.runPostOrganizer(app.core())) {
        setStartupDiagnosticPhase("application.post_organizer.exit");
        writeStartupDiagnosticEvent("application.post_organizer.early_exit");
        return *r;
      }

      // run the main window
      setStartupDiagnosticPhase("application.run");
      const auto r = app.run(multiProcess);
      writeStartupDiagnosticEvent("application.run.returned");

      if (r == RestartExitCode) {
        // Qt can leave the existing event loop in a quit state after a restart.
        // Start a clean process after this one releases its instance lock.
        return kFreshProcessRestartExitCode;
      }

      return r;
    } catch (const std::exception& e) {
      setStartupDiagnosticPhase("startup.std_exception");
      writeStartupDiagnosticEvent("startup.std_exception");
      reportError(e.what());
      return 1;
    } catch (...) {
      setStartupDiagnosticPhase("startup.unknown_exception");
      writeStartupDiagnosticEvent("startup.unknown_exception");
      throw;
    }  // cov-exclude: every path through the loop returns, continues or throws
  }    // cov-exclude: every path through the loop returns, continues or throws
}

LONG WINAPI onUnhandledException(_EXCEPTION_POINTERS* ptrs)
{
  // checked here so the function and its buffer are only entered when on
  if (diagnosticsEnabled()) {
    writeMemoryDiagnostic(ptrs, "unhandled");
  }

  const auto path = OrganizerCore::getGlobalCoreDumpPath();
  const auto type = OrganizerCore::getGlobalCoreDumpType();

  const auto r = env::coredump(path.empty() ? nullptr : path.c_str(), type, ptrs);

  if (r) {
    log::error("ModOrganizer has crashed, core dump created.");
  } else {
    log::error("ModOrganizer has crashed, core dump failed");
  }

  // g_prevExceptionFilter somehow sometimes point to this function, making this
  // recurse and create hundreds of core dump, not sure why
  if (g_prevExceptionFilter && ptrs && g_prevExceptionFilter != onUnhandledException)
    return g_prevExceptionFilter(ptrs);
  else
    return EXCEPTION_CONTINUE_SEARCH;
}

void onTerminate() noexcept
{
  __try {
    // force an exception to get a valid stack trace for this thread
    *(int*)0 = 42;
  } __except (onUnhandledException(GetExceptionInformation()),
              EXCEPTION_EXECUTE_HANDLER) {
  }

  if (g_prevTerminateHandler) {
    g_prevTerminateHandler();
  } else {
    std::abort();
  }
}

void setExceptionHandlers()
{
  // the first-chance memory hook is opt-in (MO2_REVAMPED_DIAGNOSTICS=1, see
  // docs/DIAGNOSTICS.md); the crash dump handlers below are always installed
  if (diagnosticsEnabled() &&
      InterlockedCompareExchange(&g_memoryDiagnosticHandlersInstalled, 1, 0) == 0) {
    prepareMemoryDiagnosticPath();
    AddVectoredExceptionHandler(1, onFirstChanceMemoryException);
  }

  if (g_prevExceptionFilter) {
    // already called
    return;
  }

  g_prevExceptionFilter  = SetUnhandledExceptionFilter(onUnhandledException);
  g_prevTerminateHandler = std::set_terminate(onTerminate);
}

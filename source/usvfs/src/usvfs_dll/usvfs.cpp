/*
Userspace Virtual Filesystem

Copyright (C) 2015 Sebastian Herbord. All rights reserved.

This file is part of usvfs.

usvfs is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

usvfs is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with usvfs. If not, see <http://www.gnu.org/licenses/>.
*/
#include "usvfs.h"
#include "hookmanager.h"
#include "loghelpers.h"
#include "redirectiontree.h"
#include "usvfs_version.h"
#include "usvfsparametersprivate.h"
#include <inject.h>
#include <shmlogger.h>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <stringcast.h>
#include <ttrampolinepool.h>
#include <winapi.h>

// note that there's a mix of boost and std filesystem stuff in this file and
// that they're not completely compatible
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>

namespace bfs = boost::filesystem;
namespace ush = usvfs::shared;
namespace bip = boost::interprocess;
namespace ba  = boost::algorithm;

using usvfs::log::ConvertLogLevel;

usvfs::HookManager* manager    = nullptr;
usvfs::HookContext* context    = nullptr;
HMODULE dllModule              = nullptr;
PVOID exceptionHandler         = nullptr;
CrashDumpsType usvfs_dump_type = CrashDumpsType::None;
std::wstring usvfs_dump_path;

// this is called for every single file, so it's a bit long winded, but it's
// as fast as it gets, probably
//
template <std::size_t LongestExtension, std::size_t ExtensionsCount>
bool extensionMatchesCI(
    std::string_view name,
    const std::array<std::string_view, ExtensionsCount>& extensionsLC,
    const std::array<std::string_view, ExtensionsCount>& extensionsUC)
{
  constexpr std::size_t longestExtensionWithDot = LongestExtension + 1;

  // quick check
  if (name.size() < longestExtensionWithDot) {
    return false;  // cov-exclude: the argument is a full path, which is always longer than the longest extension
  }

  // for each extension
  for (std::size_t i = 0; i < ExtensionsCount; ++i) {
    const std::size_t extensionLength        = extensionsLC[i].size();
    const std::size_t extensionLengthWithDot = extensionLength + 1;

    // check size
    if (name.size() < extensionLengthWithDot) {
      continue;  // cov-exclude: the argument is a full path, which is always longer than any extension
    }

    // check dot
    if (name[name.size() - extensionLengthWithDot] != '.') {
      continue;
    }

    // starts at one past the dot
    const auto* p = name.data() + name.size() - extensionLength;

    // set to false as soon as a character doesn't match
    bool found = true;

    // for each character in extension
    for (std::size_t c = 0; c < extensionLength; ++c) {
      // checking both lowercase and uppercase
      if (*p != extensionsLC[i][c] && *p != extensionsUC[i][c]) {
        // neither
        found = false;
        break;
      }

      // matches, check next
      ++p;
    }

    if (found) {
      return true;
    }
  }

  return false;
}

bool shouldAddToInverseTree(std::string_view name)
{
  static std::array<std::string_view, 3> extensionsLC{"exe", "dll"};
  static std::array<std::string_view, 3> extensionsUC{"EXE", "DLL"};

  // must be changed if any extension longer than 3 letters is added
  constexpr std::size_t longestExtension = 3;

  return extensionMatchesCI<longestExtension>(name, extensionsLC, extensionsUC);
}

//
// Logging
//

void InitLoggingInternal(bool toConsole, bool connectExistingSHM)
{
  try {
    if (!toConsole && !SHMLogger::isInstantiated()) {
      if (connectExistingSHM) {
        SHMLogger::open("usvfs");
      } else {
        SHMLogger::create("usvfs");
      }
    }

    // a temporary logger was created in DllMain
    spdlog::drop("usvfs");
#pragma message("need a customized name for the shm")
    auto logger = spdlog::get("usvfs");
    if (logger.get() == nullptr) {
      logger = toConsole ? spdlog::create<spdlog::sinks::stdout_sink_mt>("usvfs")
                         : spdlog::create<usvfs::sinks::shm_sink>("usvfs", "usvfs");
      logger->set_pattern("%H:%M:%S.%e [%L] %v");
    }
    logger->set_level(spdlog::level::debug);

    spdlog::drop("hooks");
    logger = spdlog::get("hooks");
    if (logger.get() == nullptr) {
      logger = toConsole ? spdlog::create<spdlog::sinks::stdout_sink_mt>("hooks")
                         : spdlog::create<usvfs::sinks::shm_sink>("hooks", "usvfs");
      logger->set_pattern("%H:%M:%S.%e <%P:%t> [%L] %v");
    }
    logger->set_level(spdlog::level::debug);
  } catch (const std::exception&) {
    // TODO should really report this
    // OutputDebugStringA((boost::format("init exception: %1%\n") %
    // e.what()).str().c_str());
    // cov-exclude-begin: the shared memory log can't be created or opened
    if (spdlog::get("usvfs").get() == nullptr) {
      spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");
    }
    if (spdlog::get("hooks").get() == nullptr) {
      spdlog::create<spdlog::sinks::null_sink_mt>("hooks");
    }
  }
    // cov-exclude-end

  spdlog::get("usvfs")->info("usvfs dll {} initialized in process {}",
                             USVFS_VERSION_STRING, GetCurrentProcessId());
}

void WINAPI usvfsInitLogging(bool toConsole)
{
  InitLoggingInternal(toConsole, false);
}

extern "C" DLLEXPORT bool WINAPI usvfsGetLogMessages(LPSTR buffer, size_t size,
                                                     bool blocking)
{
  buffer[0] = '\0';
  try {
    if (blocking) {
      SHMLogger::instance().get(buffer, size);
      return true;
    } else {
      return SHMLogger::instance().tryGet(buffer, size);
    }
  // cov-exclude-begin: the log queue is broken
  } catch (const std::exception& e) {
    _snprintf_s(buffer, size, _TRUNCATE, "Failed to retrieve log messages: %s",
                e.what());
    return false;
  }
  // cov-exclude-end
}

void SetLogLevel(LogLevel level)
{
  spdlog::get("usvfs")->set_level(ConvertLogLevel(level));
  spdlog::get("hooks")->set_level(ConvertLogLevel(level));
}

void WINAPI usvfsUpdateParameters(usvfsParameters* p)
{
  spdlog::get("usvfs")->info("updating parameters:\n"
                             " . debugMode: {}\n"
                             " . log level: {}\n"
                             " . dump type: {}\n"
                             " . dump path: {}\n"
                             " . delay process: {}ms",
                             p->debugMode, usvfsLogLevelToString(p->logLevel),
                             usvfsCrashDumpTypeToString(p->crashDumpsType),
                             p->crashDumpsPath, p->delayProcessMs);

  // update actual values used:
  usvfs_dump_type = p->crashDumpsType;
  usvfs_dump_path =
      ush::string_cast<std::wstring>(p->crashDumpsPath, ush::CodePage::UTF8);
  SetLogLevel(p->logLevel);

  // update parameters in context so spawned process will inherit changes:
  context->setDebugParameters(p->logLevel, p->crashDumpsType, p->crashDumpsPath,
                              std::chrono::milliseconds(p->delayProcessMs));
}

//
// Structured Exception handling
//

std::wstring generate_minidump_name(const wchar_t* dumpPath)
{
  DWORD pid = GetCurrentProcessId();
  wchar_t pname[100];
  if (GetModuleBaseName(GetCurrentProcess(), NULL, pname, _countof(pname)) == 0)
    return std::wstring();  // cov-exclude: a process that has no module name

  // find an available name:
  wchar_t dmpFile[MAX_PATH];
  int count = 0;
  _snwprintf_s(dmpFile, _TRUNCATE, L"%s\\%s-%lu.dmp", dumpPath, pname, pid);
  while (winapi::ex::wide::fileExists(dmpFile)) {
    if (++count > 99)
      return std::wstring();
    _snwprintf_s(dmpFile, _TRUNCATE, L"%s\\%s-%lu_%02d.dmp", dumpPath, pname, pid,
                 count);
  }
  return dmpFile;
}

int createMiniDumpImpl(PEXCEPTION_POINTERS exceptionPtrs, CrashDumpsType type,
                       const wchar_t* dumpPath, HMODULE dbgDLL)
{
  typedef BOOL(WINAPI * FuncMiniDumpWriteDump)(
      HANDLE process, DWORD pid, HANDLE file, MINIDUMP_TYPE dumpType,
      const PMINIDUMP_EXCEPTION_INFORMATION exceptionParam,
      const PMINIDUMP_USER_STREAM_INFORMATION userStreamParam,
      const PMINIDUMP_CALLBACK_INFORMATION callbackParam);

  // notice we avoid logging here on purpose because this is called from the VEHandler
  // and the logger can crash it in extreme cases.
  // additionally it is also called for MO crashes which use it's own logging.
  winapi::ex::wide::createPath(dumpPath);

  auto dmpName = generate_minidump_name(dumpPath);
  if (dmpName.empty())
    return 4;

  FuncMiniDumpWriteDump funcDump = reinterpret_cast<FuncMiniDumpWriteDump>(
      GetProcAddress(dbgDLL, "MiniDumpWriteDump"));
  if (!funcDump)
    return 5;  // cov-exclude: dbghelp.dll without MiniDumpWriteDump

  HANDLE dumpFile = winapi::wide::createFile(dmpName)
                        .createAlways()
                        .access(GENERIC_WRITE)
                        .share(FILE_SHARE_WRITE)();
  if (dumpFile != INVALID_HANDLE_VALUE) {
    DWORD dumpType = MiniDumpNormal | MiniDumpWithHandleData |
                     MiniDumpWithUnloadedModules | MiniDumpWithProcessThreadData;
    if (type == CrashDumpsType::Data)
      dumpType |= MiniDumpWithDataSegs;
    if (type == CrashDumpsType::Full)
      dumpType |= MiniDumpWithFullMemory;

    _MINIDUMP_EXCEPTION_INFORMATION exceptionInfo;
    exceptionInfo.ThreadId          = GetCurrentThreadId();
    exceptionInfo.ExceptionPointers = exceptionPtrs;
    exceptionInfo.ClientPointers    = FALSE;

    BOOL success = funcDump(GetCurrentProcess(), GetCurrentProcessId(), dumpFile,
                            static_cast<MINIDUMP_TYPE>(dumpType), &exceptionInfo,
                            nullptr, nullptr);

    CloseHandle(dumpFile);

    return success ? 0 : 7;
  } else
    return 6;
}

int WINAPI usvfsCreateMiniDump(PEXCEPTION_POINTERS exceptionPtrs, CrashDumpsType type,
                               const wchar_t* dumpPath)
{
  if (type == CrashDumpsType::None)
    return 0;

  int res = 1;
  if (HMODULE dbgDLL = LoadLibraryW(L"dbghelp.dll")) {
    try {
      res = createMiniDumpImpl(exceptionPtrs, type, dumpPath, dbgDLL);
    } catch (...) {
      res = 2;
    }
    FreeLibrary(dbgDLL);
  }
  return res;
}

static bool exceptionInUSVFS(PEXCEPTION_POINTERS exceptionPtrs)
{
  if (!dllModule)  // shouldn't happen, check just in case
    return true;   // create dump to better understand how this could happen  // cov-exclude: dllModule is set when the DLL loads; kept to get a dump if it ever isn't

  std::pair<uintptr_t, uintptr_t> range = winapi::ex::getSectionRange(dllModule);

  uintptr_t exceptionAddress =
      reinterpret_cast<uintptr_t>(exceptionPtrs->ExceptionRecord->ExceptionAddress);

  return range.first <= exceptionAddress && exceptionAddress < range.second;
}

LONG WINAPI VEHandler(PEXCEPTION_POINTERS exceptionPtrs)
{
  // NOTICE: don't use logger in VEHandler as it can cause another fault causing
  // VEHandler to be called again and so on.

  if ((exceptionPtrs->ExceptionRecord->ExceptionCode < 0x80000000)  // non-critical
      ||
      (exceptionPtrs->ExceptionRecord->ExceptionCode == 0xe06d7363)) {  // cpp exception
    // don't report non-critical exceptions
    return EXCEPTION_CONTINUE_SEARCH;
  }
  /*
  if (((exceptionPtrs->ExceptionRecord->ExceptionFlags & EXCEPTION_NONCONTINUABLE) != 0)
  || (exceptionPtrs->ExceptionRecord->ExceptionCode == 0xe06d7363)) {
    // don't want to break on non-critical exceptions. 0xe06d7363 indicates a C++
  exception. why are those marked non-continuable? return EXCEPTION_CONTINUE_SEARCH;
  }
  */

  // VEHandler is called on "first-chance" exceptions which might be caught and handled.
  // Ideally we would like to use an UnhandledExceptionFilter but that fails to catch
  // crashes inside our hooks at least on x64, which is the main reason why want a crash
  // collection from usvfs. As a workaround/compromise we catch vectored exception but
  // only ones that originate directly within the usvfs code:
  if (!exceptionInUSVFS(exceptionPtrs))
    return EXCEPTION_CONTINUE_SEARCH;

  // disable our hooking mechanism to increase chances the dump writing won't crash
  // cov-exclude-begin: an exception raised inside usvfs's own code, which would take usvfs crashing
  HookLib::TrampolinePool& trampPool = HookLib::TrampolinePool::instance();
  if (&trampPool) {  // need to test this in case of crash before TrampolinePool
                     // initialized
    trampPool.forceUnlockBarrier();
    trampPool.setBlock(true);
  }

  usvfsCreateMiniDump(exceptionPtrs, usvfs_dump_type, usvfs_dump_path.c_str());

  return EXCEPTION_CONTINUE_SEARCH;
  // cov-exclude-end
}

//
// Exported functions
//

void __cdecl InitHooks(LPVOID parameters, size_t)
{
  InitLoggingInternal(false, true);

  const usvfsParameters* params = reinterpret_cast<usvfsParameters*>(parameters);

  // there is already a wait in the constructor of HookManager, but this one is useful
  // to debug code here (from experience... ), should not wait twice since the second
  // will return true immediately
  if (params->debugMode) {
    // cov-exclude-begin: waits for a debugger to attach, would hang the test
    while (!::IsDebuggerPresent()) {
      // wait for debugger to attach
      ::Sleep(100);
    }
    // cov-exclude-end
  }

  usvfs_dump_type = params->crashDumpsType;
  usvfs_dump_path =
      ush::string_cast<std::wstring>(params->crashDumpsPath, ush::CodePage::UTF8);

  if (params->delayProcessMs > 0) {
    ::Sleep(static_cast<unsigned long>(params->delayProcessMs));
  }

  SetLogLevel(params->logLevel);

  if (exceptionHandler == nullptr) {
    if (usvfs_dump_type != CrashDumpsType::None)
      exceptionHandler = ::AddVectoredExceptionHandler(0, VEHandler);
  } else {
    spdlog::get("usvfs")->info("vectored exception handler already active");  // cov-exclude: InitHooks called twice in one process
    // how did this happen??
  }

  spdlog::get("usvfs")->info(
      "inithooks called {0} in process {1}:{2} (log level {3}, dump type {4}, dump "
      "path {5})",
      params->instanceName, winapi::ansi::getModuleFileName(nullptr),
      ::GetCurrentProcessId(), static_cast<int>(params->logLevel),
      static_cast<int>(params->crashDumpsType), params->crashDumpsPath);

  try {
    manager = new usvfs::HookManager(*params, dllModule);

    auto context   = manager->context();
    auto exePath   = boost::dll::program_location();
    auto libraries = context->librariesToForceLoad(exePath.filename().c_str());
    for (auto library : libraries) {
      if (std::filesystem::exists(library)) {
        const auto ret = LoadLibraryExW(library.c_str(), NULL, 0);
        if (ret) {
          spdlog::get("usvfs")->info("inithooks succeeded to force load {0}",
                                     ush::string_cast<std::string>(library).c_str());
        } else {
          spdlog::get("usvfs")->critical(
              "inithooks failed to force load {0}",
              ush::string_cast<std::string>(library).c_str());
        }
      }
    }

    spdlog::get("usvfs")->info("inithooks in process {0} successful",
                               ::GetCurrentProcessId());

  } catch (const std::exception& e) {
    // cov-exclude-begin: the hook manager can't be created
    spdlog::get("usvfs")->debug("failed to initialise hooks: {0}", e.what());
  }
    // cov-exclude-end
}

void WINAPI usvfsGetCurrentVFSName(char* buffer, size_t size)
{
  ush::strncpy_sz(buffer, context->callParameters().currentSHMName, size);
}

BOOL WINAPI usvfsCreateVFS(const usvfsParameters* p)
{
  usvfs::HookContext::remove(p->instanceName);
  return usvfsConnectVFS(p);
}

BOOL WINAPI usvfsConnectVFS(const usvfsParameters* params)
{
  if (spdlog::get("usvfs").get() == nullptr) {
    // create temporary logger so we don't get null-pointer exceptions
    spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");  // cov-exclude: the logger already exists by the time a VFS is connected
  }

  try {
    usvfsDisconnectVFS();
    context = new usvfs::HookContext(*params, dllModule);

    return TRUE;
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->debug("failed to connect to vfs: {}", e.what());
    return FALSE;
  }
}

// set once the process has started to end, see usvfsDisconnectForProcessExit()
static std::atomic<bool> processExiting{false};

void WINAPI usvfsDisconnectVFS()
{
  if (spdlog::get("usvfs").get() == nullptr) {
    // create temporary logger so we don't get null-pointer exceptions
    spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");  // cov-exclude: the logger already exists by the time a VFS is left
  }

  if (processExiting.load()) {
    // the process already left the vfs on its way out and the hooks must stay
    return;  // cov-exclude: only after usvfsDisconnectForProcessExit, which the hooks call as the process ends
  }

  spdlog::get("usvfs")->debug("remove from process {}", GetCurrentProcessId());

  // taken atomically, so two threads calling this at once never delete the same
  // object twice
  auto* oldManager = static_cast<usvfs::HookManager*>(
      InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&manager), nullptr));
  if (oldManager != nullptr) {
    delete oldManager;
  }

  auto* oldContext = static_cast<usvfs::HookContext*>(
      InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&context), nullptr));
  if (oldContext != nullptr) {
    delete oldContext;
    spdlog::get("usvfs")->debug("vfs unloaded");
  }
}

// Called by the ExitProcess and NtTerminateProcess hooks when this process ends.
// It used to call usvfsDisconnectVFS(), which deletes the hook manager and the
// context and removes every hook while the process's other threads still run:
// a thread inside a hook then reads the freed context (HookContext::readAccess
// locks a mutex inside it), and two threads exiting at once deleted the same
// objects twice. Both ended in heap corruption (0xc0000374) or an access
// violation when games closed. Now the process only leaves the shared process
// list and drops its connection, once; the hooks and the context stay valid
// until the process is gone, which also keeps file access from DLLs unloading
// at exit inside the vfs.
void usvfsDisconnectForProcessExit()
{
  if (processExiting.exchange(true)) {
    // another thread is already ending the process
    usvfs::sinks::shm_sink::closeForProcessExit();
    return;
  }

  if (spdlog::get("usvfs").get() == nullptr) {
    spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");  // cov-exclude: the logger already exists when the process ends
  }

  try {
    if (manager != nullptr) {
      manager->context()->releaseForProcessExit();
    // cov-exclude-begin: usvfsDisconnectForProcessExit is called by the hooks, which only run in a process that has a hook manager
    } else if (context != nullptr) {
      context->releaseForProcessExit();
    }
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->debug("failed to leave the vfs on exit: {}", e.what());
  }
    // cov-exclude-end

  // the other threads are killed right after this; none of them may be inside the
  // shared log queue then, see shm_sink::closeForProcessExit()
  usvfs::sinks::shm_sink::closeForProcessExit();
}

// started: when the registered process started (0 if unknown); a live process with
// the same id that started at another time is a program that got the id after the
// registered one ended without leaving the list, and does not count
bool processStillActive(DWORD pid, uint64_t started)
{
  HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);

  if (proc == nullptr) {
    return false;
  }

  ON_BLOCK_EXIT([&]() {
    if (proc != INVALID_HANDLE_VALUE)
      ::CloseHandle(proc);
  });

  DWORD exitCode;
  if (!GetExitCodeProcess(proc, &exitCode)) {
    // cov-exclude-begin: GetExitCodeProcess fails on a handle that was just opened
    spdlog::get("usvfs")->warn("failed to query exit code on process {}: {}", pid,
                               ::GetLastError());
    return false;
    // cov-exclude-end
  }
  if (exitCode != STILL_ACTIVE) {
    return false;
  }
  if (started != 0 && processStartTime(proc) != started) {
    spdlog::get("usvfs")->debug("process id {} now belongs to another program", pid);
    return false;
  }
  return true;
}

BOOL WINAPI usvfsGetVFSProcessList(size_t* count, LPDWORD processIDs)
{
  if (count == nullptr) {
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
  }

  if (context == nullptr) {
    *count = 0;
  } else {
    size_t realCount = 0;
    for (const auto& [pid, started] : context->registeredProcessStarts()) {
      if (processStillActive(pid, started)) {
        if ((realCount < *count) && (processIDs != nullptr)) {
          processIDs[realCount] = pid;
        }

        ++realCount;
      }  // else the process has already ended
    }
    *count = realCount;
  }
  return TRUE;
}

BOOL WINAPI usvfsGetVFSProcessList2(size_t* count, DWORD** buffer)
{
  if (!count || !buffer) {
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
  }

  *count  = 0;
  *buffer = nullptr;

  std::vector<DWORD> pids;
  for (const auto& [pid, started] : context->registeredProcessStarts()) {
    if (processStillActive(pid, started)) {
      pids.push_back(pid);
    }
  }

  if (pids.empty()) {
    return TRUE;
  }

  *count  = pids.size();
  *buffer = static_cast<DWORD*>(std::calloc(pids.size(), sizeof(DWORD)));

  std::copy(pids.begin(), pids.end(), *buffer);

  return TRUE;
}

void WINAPI usvfsClearVirtualMappings()
{
  context->redirectionTable()->clear();
  context->inverseTable()->clear();
}

void WINAPI usvfsReserveVirtualMappings(size_t directoryLinks)
{
  // the bench's 300 mods of ~160 files each take ~20 MiB of tree (~400 bytes per
  // file, ~64 KiB per mod)
  constexpr size_t bytesPerLink = 64 * 1024;
  // the block is mapped into every hooked process, x86 games too, whose address space
  // is tight, so they get a lower cap; past this the tree grows on demand
#ifdef _WIN64
  constexpr size_t mostReserved = 128ull * 1024 * 1024;
#else
  constexpr size_t mostReserved = 32ull * 1024 * 1024;
#endif

  try {
    auto& table = context->redirectionTable();

    const size_t wanted =
        std::min(directoryLinks, mostReserved / bytesPerLink) * bytesPerLink;

    // one of the sizes growing on demand would reach (the block doubles), so a list
    // that needs at least the estimate maps no more than it does today; a list of big
    // mods still grows past it, and only a list of tiny mods maps more than it needs
    void* buffer = nullptr;
    size_t size  = 0;
    table.getBuffer(buffer, size);
    if (size == 0) {
      return;
    }
    while (size < wanted) {
      size *= 2;
    }

    if (table.reserve(size)) {
      context->updateParameters();
    }
  // cov-exclude-begin: out of memory while reserving tree memory
  } catch (const std::exception& e) {
    // the tree grows on demand as before
    spdlog::get("usvfs")->warn("failed to reserve tree memory for {} links: {}",
                               directoryLinks, e.what());
  }
  // cov-exclude-end
}

/// ensure the specified path exists. If a physical path of the same name
/// exists, it is inserted into the virtual directory as an empty reference. If
/// the path doesn't exist virtually and can't be cloned from a physical
/// directory, this returns false
/// \todo if this fails (i.e. not all intermediate directories exists) any
/// intermediate directories already created aren't removed
bool assertPathExists(usvfs::RedirectionTreeContainer& table, LPCWSTR path)
{
  bfs::path p(path);
  p = p.parent_path();

  usvfs::RedirectionTree::NodeT* current = table.get();

  for (auto iter = p.begin(); iter != p.end(); iter = ush::nextIter(iter, p.end())) {
    if (current->exists(iter->string().c_str())) {
      // subdirectory exists virtually, all good
      usvfs::RedirectionTree::NodePtrT found = current->node(iter->string().c_str());
      current                                = found.get().get();
    } else {
      // targetPath is relative to the last rerouted "real" path. This means
      // that if virtual c:/foo maps to real c:/windows then creating virtual
      // c:/foo/bar will map to real c:/windows/bar
      bfs::path targetPath = current->data().linkTarget.size() > 0
                                 ? bfs::path(current->data().linkTarget.c_str()) / *iter
                                 : *iter / "\\";

      // is_directory returns false for symlinks and reparse points,
      // which causes this function to fail if the target path contains
      // either of those. paths containing reparse points is a common
      // scenario when running under Wine, so check for those explicitly.
      // this check could have a false positive if the path contains a
      // symlink to a file, but such a scenario is extremely unlikely.
      if (is_directory(targetPath) || is_symlink(targetPath) ||
          status(targetPath).type() == bfs::file_type::reparse_file) {
        usvfs::RedirectionTree::NodePtrT newNode =
            table.addDirectory(current->path() / *iter, targetPath.string().c_str(),
                               ush::FLAG_DUMMY, false);
        current = newNode.get().get();
      } else {
        spdlog::get("usvfs")->info("{} doesn't exist", targetPath.c_str());
        return false;
      }
    }
  }

  return true;
}

static bool fileNameInSkipSuffixes(const std::string& fileNameUtf8,
                                   const std::vector<std::string>& skipFileSuffixes)
{
  for (const auto& skipFileSuffix : skipFileSuffixes) {
    if (boost::algorithm::iends_with(fileNameUtf8, skipFileSuffix)) {
      spdlog::get("usvfs")->debug(
          "file '{}' should be skipped, matches file suffix '{}'", fileNameUtf8,
          skipFileSuffix);
      return true;
    }
  }
  return false;
}

static bool fileNameInSkipDirectories(const std::string& directoryNameUtf8,
                                      const std::vector<std::string>& skipDirectories)
{
  for (const auto& skipDir : skipDirectories) {
    if (boost::algorithm::iequals(directoryNameUtf8, skipDir)) {
      spdlog::get("usvfs")->debug("directory '{}' should be skipped",
                                  directoryNameUtf8);
      return true;
    }
  }
  return false;
}

BOOL WINAPI usvfsVirtualLinkFile(LPCWSTR source, LPCWSTR destination,
                                 unsigned int flags)
{
  // TODO difference between winapi and ntdll api regarding system32 vs syswow64
  // (and other windows links?)
  try {
    if (!assertPathExists(context->redirectionTable(), destination)) {
      SetLastError(ERROR_PATH_NOT_FOUND);
      return FALSE;
    }

    const auto skipFileSuffixes = context->skipFileSuffixes();

    std::string sourceU8 = ush::string_cast<std::string>(source, ush::CodePage::UTF8);

    // Check if the file should be skipped
    if (fileNameInSkipSuffixes(sourceU8, skipFileSuffixes)) {
      // return false when we want to fail when the file is skipped
      return (flags & LINKFLAG_FAILIFSKIPPED) ? FALSE : TRUE;
    }

    // flags, then whether to overwrite: a bool passed as the flags made every linked
    // file a directory node, and LINKFLAG_FAILIFEXISTS never kept an existing link
    auto res = context->redirectionTable().addFile(
        bfs::path(destination), usvfs::RedirectionDataLocal(sourceU8), 0,
        !(flags & LINKFLAG_FAILIFEXISTS));

    if (shouldAddToInverseTree(sourceU8)) {
      std::string destinationU8 =
          ush::string_cast<std::string>(destination, ush::CodePage::UTF8);

      context->inverseTable().addFile(bfs::path(source),
                                      usvfs::RedirectionDataLocal(destinationU8), 0,
                                      true);
    }

    context->updateParameters();

    if (res.get() == nullptr) {
      // the tree structure currently doesn't provide useful error codes but
      // this is currently the only reason
      // we would return a nullptr.
      SetLastError(ERROR_FILE_EXISTS);
      return FALSE;
    } else {
      return TRUE;
    }
  // cov-exclude-begin: out of memory while linking a file
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->error("failed to copy file {}", e.what());
    // TODO: no clue what's wrong
    SetLastError(ERROR_INVALID_DATA);
    return FALSE;
  }
  // cov-exclude-end
}

/**
 * @brief extract the flags relevant to redirection
 */
static usvfs::shared::TreeFlags convertRedirectionFlags(unsigned int flags)
{
  usvfs::shared::TreeFlags result = 0;
  if (flags & LINKFLAG_CREATETARGET) {
    result |= usvfs::shared::FLAG_CREATETARGET;
  }
  return result;
}

namespace
{

// what linking one folder needs besides its paths, the same for all its subfolders
struct LinkFolderJob
{
  unsigned int flags;
  const std::vector<std::string>& skipDirectories;
  const std::vector<std::string>& skipFileSuffixes;
};

// a folder of a mod and everything below it, listed before anything goes into the tree
struct ListedFolder
{
  // no trailing separator
  std::wstring source;
  std::vector<winapi::ex::wide::FileResult> entries;
  // the subfolders that get linked (see linkedSubfolder()), in the order of `entries`
  std::vector<std::unique_ptr<ListedFolder>> subfolders;
};

bool isDotOrDotDot(const std::wstring& name)
{
  return name == L"." || name == L"..";
}

// whether a listed entry is a subfolder that gets linked: listing and linking must
// agree on this, so both ask here
bool linkedSubfolder(const winapi::ex::wide::FileResult& file,
                     const std::vector<std::string>& skipDirectories)
{
  if (!(file.attributes & FILE_ATTRIBUTE_DIRECTORY) || isDotOrDotDot(file.fileName)) {
    return false;
  }
  return skipDirectories.empty() ||
         !fileNameInSkipDirectories(
             ush::string_cast<std::string>(file.fileName.c_str(), ush::CodePage::UTF8),
             skipDirectories);
}

// lists one folder into `folder` (whose source is set) and adds its subfolders, not
// listed yet; a folder that can't be read is linked empty
void listFolder(ListedFolder& folder,
                const std::vector<std::string>& skipDirectories) noexcept
{
  try {
    std::wstring path = folder.source;
    if (path.length() >= MAX_PATH && !ush::startswith(path.c_str(), LR"(\\?\)"))
      path = LR"(\\?\)" + path;

    folder.entries = winapi::ex::wide::quickFindFiles(path.c_str(), L"*");
    for (const auto& file : folder.entries) {
      if (linkedSubfolder(file, skipDirectories)) {
        auto sub    = std::make_unique<ListedFolder>();
        sub->source = folder.source + L"\\" + file.fileName;
        folder.subfolders.push_back(std::move(sub));
      }
    }
  } catch (const std::exception& e) {
    // out of memory: this folder is linked empty
    // cov-exclude-begin: out of memory while listing a folder
    folder.entries.clear();
    folder.subfolders.clear();
    try {
      spdlog::get("usvfs")->error("failed to list {}: {}",
                                  ush::string_cast<std::string>(folder.source),
                                  e.what());
    } catch (...) {
    }
  }
    // cov-exclude-end
}

// lists a mod folder and its subfolders, several at a time: with warm caches about two
// thirds of linking a mod is opening and reading its folders, one system call after
// the other; the tree itself is only touched afterwards, on the calling thread
//
// the helpers run on the process's default thread pool and run() waits for all of
// them, so nothing outlives the call
class FolderLister
{
public:
  explicit FolderLister(const std::vector<std::string>& skipDirectories)
      : m_skipDirectories(skipDirectories)
  {}

  FolderLister(const FolderLister&)            = delete;
  FolderLister& operator=(const FolderLister&) = delete;

  void run(ListedFolder& root)
  {
    // most mods have a handful of folders: the first level is listed here, and
    // helpers only start when there's more than one subfolder to list
    list(root);

    size_t helpers = 0;
    {
      std::lock_guard lock(m_mutex);
      for (auto& sub : root.subfolders) {
        m_queue.push_back(sub.get());
      }
      m_pending = m_queue.size();
      if (m_pending == 0) {
        return;
      }
      helpers   = std::min(m_pending - 1, MostHelpers);
      m_helpers = helpers;
    }

    for (size_t i = 0; i < helpers; ++i) {
      if (!TrySubmitThreadpoolCallback(&FolderLister::helper, this, nullptr)) {
        // cov-exclude-begin: the thread pool refuses another helper
        std::lock_guard lock(m_mutex);
        m_helpers -= helpers - i;
        break;
        // cov-exclude-end
      }
    }

    work();

    std::unique_lock lock(m_mutex);
    m_changed.wait(lock, [this] {
      return m_helpers == 0;
    });
  }

private:
  // threads besides the caller's; directory reads don't scale much further, and a hard
  // disk prefers few
  static constexpr size_t MostHelpers = 3;

  const std::vector<std::string>& m_skipDirectories;
  std::mutex m_mutex;
  std::condition_variable m_changed;
  std::deque<ListedFolder*> m_queue;
  // folders queued or being listed
  size_t m_pending = 0;
  // helpers that haven't returned yet
  size_t m_helpers = 0;

  static void CALLBACK helper(PTP_CALLBACK_INSTANCE, void* self)
  {
    auto* lister = static_cast<FolderLister*>(self);
    lister->work();

    std::lock_guard lock(lister->m_mutex);
    --lister->m_helpers;
    lister->m_changed.notify_all();
  }

  void work()
  {
    for (;;) {
      ListedFolder* folder = nullptr;
      {
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] {
          return !m_queue.empty() || m_pending == 0;
        });
        if (m_queue.empty()) {
          return;
        }
        folder = m_queue.front();
        m_queue.pop_front();
      }

      list(*folder);

      {
        std::lock_guard lock(m_mutex);
        for (auto& sub : folder->subfolders) {
          m_queue.push_back(sub.get());
        }
        m_pending += folder->subfolders.size();
        --m_pending;
      }
      m_changed.notify_all();
    }
  }

  void list(ListedFolder& folder) noexcept { listFolder(folder, m_skipDirectories); }
};

// links the listed files of `folder` (`sourceU8` is its path in UTF-8) into the
// directory node of `cursor`, and its subfolders; each file is added directly below its
// folder's node, so nothing walks the tree from the root or builds a path per file
//
// returns false only where the old recursive calls did: a skipped name with
// LINKFLAG_FAILIFSKIPPED stops this folder (its parent goes on)
bool linkListedFolder(const LinkFolderJob& job, const ListedFolder& folder,
                      const std::string& sourceU8,
                      usvfs::RedirectionTreeContainer::DirectoryCursor& cursor)
{
  auto& table = context->redirectionTable();

  // the inverse tree only gets executables and libraries, so its folder node is
  // found or added the first time one shows up
  usvfs::RedirectionTreeContainer::DirectoryCursor inverseCursor;

  size_t nextSubfolder = 0;

  for (const winapi::ex::wide::FileResult& file : folder.entries) {
    if (file.attributes & FILE_ATTRIBUTE_DIRECTORY) {
      if (isDotOrDotDot(file.fileName)) {
        continue;
      }

      if (!linkedSubfolder(file, job.skipDirectories)) {
        // Fail if we desire to fail when a dir/file is skipped
        if (job.flags & LINKFLAG_FAILIFSKIPPED) {
          spdlog::get("usvfs")->debug(
              "directory '{}' skipped, failing as defined by link flags",
              ush::string_cast<std::string>(file.fileName.c_str(),
                                            ush::CodePage::UTF8));
          return false;
        }

        continue;
      }

      const ListedFolder& subfolder = *folder.subfolders[nextSubfolder++];

      // a subfolder used to be linked by calling usvfsVirtualLinkDirectoryStatic
      // again, whose result was ignored: the same checks and the same flags here
      try {
        if ((job.flags & LINKFLAG_FAILIFEXISTS) &&
            winapi::ex::wide::fileExists(
                (ush::string_cast<std::wstring>(cursor.path, ush::CodePage::UTF8) +
                 L"\\" + file.fileName)
                    .c_str())) {
          continue;  // cov-exclude: only a file created while the link runs: the link already fails when its destination folder exists
        }

        const auto nameU8 =
            ush::string_cast<std::string>(file.fileName.c_str(), ush::CodePage::UTF8);
        const std::string subSourceU8 = sourceU8 + "\\" + nameU8;
        usvfs::RedirectionTreeContainer::DirectoryCursor sub;
        if (!table.addDirectoryIn(
                cursor, nameU8, usvfs::RedirectionDataLocal(subSourceU8 + "\\"),
                usvfs::shared::FLAG_DIRECTORY | convertRedirectionFlags(job.flags),
                (job.flags & LINKFLAG_CREATETARGET) != 0, sub)) {
          continue;  // cov-exclude: addDirectoryIn fails only without the parent folder, which it adds itself
        }

        linkListedFolder(job, subfolder, subSourceU8, sub);
      } catch (const std::exception& e) {
        // cov-exclude-begin: an exception while linking a subfolder (out of memory)
        spdlog::get("usvfs")->error("failed to copy file {}", e.what());
      }
        // cov-exclude-end
    } else {
      const auto nameU8 =
          ush::string_cast<std::string>(file.fileName.c_str(), ush::CodePage::UTF8);

      // Check if the file should be skipped
      if (fileNameInSkipSuffixes(nameU8, job.skipFileSuffixes)) {
        // Fail if we desire to fail when a dir/file is skipped
        if (job.flags & LINKFLAG_FAILIFSKIPPED) {
          spdlog::get("usvfs")->debug(
              "file '{}' skipped, failing as defined by link flags", nameU8);
          return false;
        }

        continue;
      }

      std::string target;
      target.reserve(sourceU8.size() + 1 + nameU8.size());
      target.append(sourceU8).append("\\").append(nameU8);
      table.addFileIn(cursor, nameU8, usvfs::RedirectionDataLocal(std::move(target)),
                      0, true);

      if (shouldAddToInverseTree(nameU8)) {
        if (inverseCursor.path.empty()) {
          inverseCursor.path = sourceU8;
        }
        context->inverseTable().addFileIn(
            inverseCursor, nameU8,
            usvfs::RedirectionDataLocal(cursor.path + "\\" + nameU8), 0, true);
      }
    }
  }

  return true;
}

// links one directory as usvfsVirtualLinkDirectoryStatic() does; a recursive link
// takes its listing from `listed` when given (listed with the same `skipDirectories`),
// and lists its folders itself otherwise
BOOL linkDirectoryStatic(LPCWSTR source, LPCWSTR destination, unsigned int flags,
                         const std::vector<std::string>& skipDirectories,
                         const std::vector<std::string>& skipFileSuffixes,
                         const ListedFolder* listed)
{
  // TODO change notification not yet implemented
  try {
    if ((flags & LINKFLAG_FAILIFEXISTS) && winapi::ex::wide::fileExists(destination)) {
      SetLastError(ERROR_FILE_EXISTS);
      return FALSE;
    }

    if (!assertPathExists(context->redirectionTable(), destination)) {
      SetLastError(ERROR_PATH_NOT_FOUND);
      return FALSE;
    }

    const std::string sourceU8 =
        ush::string_cast<std::string>(source, ush::CodePage::UTF8);

    context->redirectionTable().addDirectory(
        destination, usvfs::RedirectionDataLocal(sourceU8 + "\\"),
        usvfs::shared::FLAG_DIRECTORY | convertRedirectionFlags(flags),
        (flags & LINKFLAG_CREATETARGET) != 0);

    bool result = true;
    if ((flags & LINKFLAG_RECURSIVE) != 0) {
      LinkFolderJob job{flags, skipDirectories, skipFileSuffixes};

      usvfs::RedirectionTreeContainer::DirectoryCursor cursor;
      cursor.path = ush::string_cast<std::string>(destination, ush::CodePage::UTF8);

      if (listed != nullptr) {
        result = linkListedFolder(job, *listed, sourceU8, cursor);
      } else {
        ListedFolder root;
        root.source = source;
        FolderLister(job.skipDirectories).run(root);

        result = linkListedFolder(job, root, sourceU8, cursor);
      }
    }

    context->updateParameters();

    return result ? TRUE : FALSE;
  // cov-exclude-begin: an exception while linking a folder (out of memory)
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->error("failed to copy file {}", e.what());
    // TODO: no clue what's wrong
    SetLastError(ERROR_INVALID_DATA);
    return FALSE;
  }
  // cov-exclude-end
}

// lists the folders of the links of a batch ahead of the one going into the tree, on
// a few threads of the process's default thread pool: with a long list of small mods
// most of the time goes into opening and reading their folders one after the other,
// and the folders of one small mod give the threads little to share
//
// the caller asks for the links in order with take() and gives each back with
// release(); helpers and the caller list folders of the earliest links first, and only
// up to MostLinksAhead links or MostEntriesHeld listed names ahead of the caller, so the
// memory held stays bounded; the link the caller waits for is always listed, however
// big it is
//
// listing only reads the mod folders on disk, which doesn't depend on the tree, so
// listing a link early gives the same names as listing it at its turn; this is only
// used in a process without hooks, where the reads can't go through the tree
class BatchLister
{
public:
  BatchLister(const usvfsDirectoryLink* links, size_t count,
              const std::vector<std::string>& skipDirectories)
      : m_links(links), m_count(count), m_skipDirectories(skipDirectories),
        m_roots(count)
  {}

  BatchLister(const BatchLister&)            = delete;
  BatchLister& operator=(const BatchLister&) = delete;

  ~BatchLister() { stop(); }

  // waits until link `index` is listed, listing folders on this thread meanwhile;
  // null for a link that isn't recursive or couldn't be queued, which lists itself
  const ListedFolder* take(size_t index)
  {
    std::unique_lock lock(m_mutex);
    m_current = index;
    admit();
    startHelpers();

    Root& root = m_roots[index];
    while (root.pending > 0) {
      if (!m_heap.empty()) {
        const Item item = pop();
        lock.unlock();
        process(item);
        lock.lock();
      } else {
        m_changed.wait(lock);  // cov-exclude: only when the helpers hold the last folders
      }
    }
    return root.folder.get();
  }

  // frees the listing of link `index` and lets the next links be listed
  void release(size_t index)
  {
    std::unique_ptr<ListedFolder> folder;
    {
      std::lock_guard lock(m_mutex);
      Root& root = m_roots[index];
      folder     = std::move(root.folder);
      m_entriesHeld -= root.entries;
      root.entries = 0;
      m_current    = index + 1;
      admit();
    }
    m_changed.notify_all();
    // freed outside the lock
    folder.reset();
  }

  // drops what's queued and waits for the helpers, which finish the folder they read
  void stop()
  {
    std::unique_lock lock(m_mutex);
    m_stopping = true;
    m_heap.clear();
    m_changed.notify_all();
    m_changed.wait(lock, [this] {
      return m_helpers == 0;
    });
  }

private:
  // threads besides the caller's, as in FolderLister: directory reads don't scale much
  // further, and a hard disk prefers few
  static constexpr size_t MostHelpers = 3;
  // how far ahead of the caller links are listed
  static constexpr size_t MostLinksAhead = 64;
  // listed names held ahead of the caller (~100 bytes each); x86 processes get less
#ifdef _WIN64
  static constexpr size_t MostEntriesHeld = 256 * 1024;
#else
  static constexpr size_t MostEntriesHeld = 64 * 1024;
#endif

  struct Root
  {
    std::unique_ptr<ListedFolder> folder;
    // folders of this link queued or being listed
    size_t pending = 0;
    // names listed for this link so far
    size_t entries = 0;
  };

  // a folder to list; the earliest link first, then in the order they were found
  struct Item
  {
    size_t link;
    size_t order;
    ListedFolder* folder;
  };

  static bool later(const Item& a, const Item& b)
  {
    return a.link != b.link ? a.link > b.link : a.order > b.order;
  }

  const usvfsDirectoryLink* m_links;
  const size_t m_count;
  const std::vector<std::string>& m_skipDirectories;

  std::mutex m_mutex;
  std::condition_variable m_changed;
  std::vector<Root> m_roots;
  // a heap by later(), so the earliest link's folders come first
  std::vector<Item> m_heap;
  size_t m_order = 0;
  // links [0, m_admitted) were queued
  size_t m_admitted = 0;
  // the link the caller waits for or links next
  size_t m_current     = 0;
  size_t m_entriesHeld = 0;
  // helpers that haven't returned yet
  size_t m_helpers      = 0;
  bool m_helpersStarted = false;
  bool m_stopping       = false;

  // queues links up to the limits; called with the lock held
  void admit() noexcept
  {
    while (m_admitted < m_count && !m_stopping &&
           (m_admitted <= m_current ||
            (m_admitted - m_current < MostLinksAhead &&
             m_entriesHeld < MostEntriesHeld))) {
      const size_t index             = m_admitted++;
      const usvfsDirectoryLink& link = m_links[index];
      if ((link.flags & LINKFLAG_RECURSIVE) == 0 || link.source == nullptr) {
        continue;
      }

      try {
        auto folder    = std::make_unique<ListedFolder>();
        folder->source = link.source;
        m_heap.reserve(m_heap.size() + 1);
        m_heap.push_back(Item{index, m_order++, folder.get()});
        std::push_heap(m_heap.begin(), m_heap.end(), later);
        m_roots[index].folder  = std::move(folder);
        m_roots[index].pending = 1;
      // cov-exclude-begin: out of memory while queueing a folder
      } catch (const std::exception&) {
        // out of memory: take() gives null and the link lists itself
      }
      // cov-exclude-end
    }
  }

  // called with the lock held
  void startHelpers() noexcept
  {
    if (m_helpersStarted) {
      return;
    }
    m_helpersStarted = true;

    for (size_t i = 0; i < MostHelpers; ++i) {
      ++m_helpers;
      if (!TrySubmitThreadpoolCallback(&BatchLister::helper, this, nullptr)) {
        // cov-exclude-begin: the thread pool refuses another helper
        --m_helpers;
        break;
        // cov-exclude-end
      }
    }
  }

  // called with the lock held and a non-empty heap
  Item pop() noexcept
  {
    std::pop_heap(m_heap.begin(), m_heap.end(), later);
    const Item item = m_heap.back();
    m_heap.pop_back();
    return item;
  }

  // lists one folder and queues its subfolders; called without the lock
  void process(const Item& item) noexcept
  {
    listFolder(*item.folder, m_skipDirectories);

    {
      std::lock_guard lock(m_mutex);
      if (!m_stopping) {
        try {
          // the only allocation, so the subfolders are queued all or none
          m_heap.reserve(m_heap.size() + item.folder->subfolders.size());
        // cov-exclude-begin: out of memory while queueing the subfolders of a folder
        } catch (const std::exception& e) {
          // out of memory: this folder is linked empty, as when it can't be read
          item.folder->entries.clear();
          item.folder->subfolders.clear();
          try {
            spdlog::get("usvfs")->error(
                "failed to list {}: {}",
                ush::string_cast<std::string>(item.folder->source), e.what());
          } catch (...) {
          }
        }
        // cov-exclude-end
        for (auto& sub : item.folder->subfolders) {
          m_heap.push_back(Item{item.link, m_order++, sub.get()});
          std::push_heap(m_heap.begin(), m_heap.end(), later);
        }

        Root& root = m_roots[item.link];
        root.pending += item.folder->subfolders.size();
        --root.pending;
        root.entries += item.folder->entries.size();
        m_entriesHeld += item.folder->entries.size();
      }
    }
    m_changed.notify_all();
  }

  static void CALLBACK helper(PTP_CALLBACK_INSTANCE, void* self)
  {
    static_cast<BatchLister*>(self)->work();
  }

  void work() noexcept
  {
    std::unique_lock lock(m_mutex);
    for (;;) {
      m_changed.wait(lock, [this] {
        return m_stopping || !m_heap.empty();
      });
      if (m_stopping) {
        break;
      }
      const Item item = pop();
      lock.unlock();
      process(item);
      lock.lock();
    }
    --m_helpers;
    // notified under the lock: stop() may return and destroy this right after
    m_changed.notify_all();
  }
};

}  // namespace

BOOL WINAPI usvfsVirtualLinkDirectoryStatic(LPCWSTR source, LPCWSTR destination,
                                            unsigned int flags)
{
  try {
    const auto skipDirectories  = context->skipDirectories();
    const auto skipFileSuffixes = context->skipFileSuffixes();
    return linkDirectoryStatic(source, destination, flags, skipDirectories,
                               skipFileSuffixes, nullptr);
  // cov-exclude-begin: an exception while linking a folder (out of memory)
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->error("failed to copy file {}", e.what());
    // TODO: no clue what's wrong
    SetLastError(ERROR_INVALID_DATA);
    return FALSE;
  }
  // cov-exclude-end
}

BOOL WINAPI usvfsVirtualLinkDirectoriesStatic(const usvfsDirectoryLink* links,
                                              size_t count, BOOL* results,
                                              usvfsLinkProgressCallback progress,
                                              void* userData)
{
  if (count > 0 && links == nullptr) {
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
  }
  if (results != nullptr) {
    std::fill(results, results + count, FALSE);
  }

  std::vector<std::string> skipDirectories;
  std::vector<std::string> skipFileSuffixes;
  std::optional<BatchLister> lister;
  try {
    // read once, so the listing and the links agree on them
    skipDirectories  = context->skipDirectories();
    skipFileSuffixes = context->skipFileSuffixes();

    // in a hooked process the folders would be read through the hooks, whose answers
    // change as the tree fills: there each link lists its folders at its turn
    if (manager == nullptr && count > 1) {
      lister.emplace(links, count, skipDirectories);
    }
  // cov-exclude-begin: an exception while starting a batch (out of memory)
  } catch (const std::exception& e) {
    spdlog::get("usvfs")->error("failed to start linking {} directories: {}", count,
                                e.what());
    SetLastError(ERROR_INVALID_DATA);
    return FALSE;
  }
  // cov-exclude-end

  for (size_t i = 0; i < count; ++i) {
    const ListedFolder* listed = lister ? lister->take(i) : nullptr;

    const BOOL result =
        linkDirectoryStatic(links[i].source, links[i].destination, links[i].flags,
                            skipDirectories, skipFileSuffixes, listed);
    if (results != nullptr) {
      results[i] = result;
    }

    if (lister) {
      lister->release(i);
    }

    if (progress != nullptr && !progress(i + 1, userData)) {
      // the helpers finish the folder they read before this returns
      lister.reset();
      SetLastError(ERROR_CANCELLED);
      return FALSE;
    }
  }

  lister.reset();
  return TRUE;
}

BOOL WINAPI usvfsCreateProcessHooked(LPCWSTR lpApplicationName, LPWSTR lpCommandLine,
                                     LPSECURITY_ATTRIBUTES lpProcessAttributes,
                                     LPSECURITY_ATTRIBUTES lpThreadAttributes,
                                     BOOL bInheritHandles, DWORD dwCreationFlags,
                                     LPVOID lpEnvironment, LPCWSTR lpCurrentDirectory,
                                     LPSTARTUPINFOW lpStartupInfo,
                                     LPPROCESS_INFORMATION lpProcessInformation)
{
  BOOL susp   = dwCreationFlags & CREATE_SUSPENDED;
  DWORD flags = dwCreationFlags | CREATE_SUSPENDED;

  BOOL blacklisted = context->executableBlacklisted(lpApplicationName, lpCommandLine);

  BOOL res = CreateProcessW(lpApplicationName, lpCommandLine, lpProcessAttributes,
                            lpThreadAttributes, bInheritHandles, flags, lpEnvironment,
                            lpCurrentDirectory, lpStartupInfo, lpProcessInformation);
  if (!res) {
    spdlog::get("usvfs")->error("failed to spawn {}",
                                ush::string_cast<std::string>(lpCommandLine));
    return FALSE;
  }

  if (!blacklisted) {
    std::wstring applicationDirPath = winapi::wide::getModuleFileName(dllModule);
    boost::filesystem::path p(applicationDirPath);
    try {
      usvfs::injectProcess(p.parent_path().wstring(), context->callParameters(),
                           *lpProcessInformation);
    } catch (const std::exception& e) {
      spdlog::get("usvfs")->error("failed to inject: {}", e.what());
      logExtInfo(e, LogLevel::Error);
      ::TerminateProcess(lpProcessInformation->hProcess, 1);
      // the caller gets FALSE and never sees these handles: they were left open
      ::CloseHandle(lpProcessInformation->hThread);
      ::CloseHandle(lpProcessInformation->hProcess);
      lpProcessInformation->hThread  = nullptr;
      lpProcessInformation->hProcess = nullptr;
      ::SetLastError(ERROR_INVALID_PARAMETER);
      return FALSE;
    }
  }

  if (!susp) {
    ResumeThread(lpProcessInformation->hThread);
  }

  return TRUE;
}

BOOL WINAPI usvfsCreateVFSDump(LPSTR buffer, size_t* size)
{
  assert(size != nullptr);
  std::ostringstream output;
  usvfs::shared::dumpTree(output, *context->redirectionTable().get());
  std::string str = output.str();
  if ((buffer != NULL) && (*size > 0)) {
    strncpy_s(buffer, *size, str.c_str(), _TRUNCATE);
  }
  bool success = *size >= str.length();
  *size        = str.length();
  return success ? TRUE : FALSE;
}

VOID WINAPI usvfsBlacklistExecutable(LPCWSTR executableName)
{
  context->blacklistExecutable(executableName);
}

VOID WINAPI usvfsClearExecutableBlacklist()
{
  context->clearExecutableBlacklist();
}

VOID WINAPI usvfsAddSkipFileSuffix(LPCWSTR fileSuffix)
{
  context->addSkipFileSuffix(fileSuffix);
}

VOID WINAPI usvfsClearSkipFileSuffixes()
{
  context->clearSkipFileSuffixes();
}

VOID WINAPI usvfsAddSkipDirectory(LPCWSTR directory)
{
  context->addSkipDirectory(directory);
}

VOID WINAPI usvfsClearSkipDirectories()
{
  context->clearSkipDirectories();
}

VOID WINAPI usvfsForceLoadLibrary(LPCWSTR processName, LPCWSTR libraryPath)
{
  context->forceLoadLibrary(processName, libraryPath);
}

VOID WINAPI usvfsClearLibraryForceLoads()
{
  context->clearLibraryForceLoads();
}

VOID WINAPI usvfsPrintDebugInfo()
{
  spdlog::get("usvfs")->warn("===== debug {} =====",
                             context->redirectionTable().shmName());
  void* buffer      = nullptr;
  size_t bufferSize = 0;
  context->redirectionTable().getBuffer(buffer, bufferSize);
  std::ostringstream temp;
  for (size_t i = 0; i < bufferSize; ++i) {
    temp << std::hex << std::setfill('0') << std::setw(2)
         << (unsigned)reinterpret_cast<char*>(buffer)[i] << " ";
    if ((i % 16) == 15) {
      spdlog::get("usvfs")->info("{}", temp.str());
      temp.str("");
      temp.clear();
    }
  }
  if (!temp.str().empty()) {
    spdlog::get("usvfs")->info("{}", temp.str());  // cov-exclude: the tree's buffer is a multiple of 16 bytes, there is never a partial last line
  }
  spdlog::get("usvfs")->warn("===== / debug {} =====",
                             context->redirectionTable().shmName());
}

const char* WINAPI usvfsVersionString()
{
  return USVFS_VERSION_STRING;
}

//
// DllMain
//

BOOL APIENTRY DllMain(HMODULE module, DWORD reasonForCall, LPVOID reserved)
{
  switch (reasonForCall) {
  case DLL_PROCESS_ATTACH: {
    dllModule = module;
  } break;
  case DLL_PROCESS_DETACH: {
    // The process is ending (reserved is set) and Windows has already ended every
    // other thread. The hooks stayed in place for them (see
    // usvfsDisconnectForProcessExit); take them out now, before this DLL's own
    // objects are destroyed, so the DLLs that unload after this one call the
    // original functions.
    if (reserved != nullptr && manager != nullptr) {
      try {
        manager->removeHooksAtProcessEnd();
      // cov-exclude-begin: the hooks could not be removed at process end
      } catch (...) {
      }
      // cov-exclude-end
    }
    if (exceptionHandler)
      ::RemoveVectoredExceptionHandler(exceptionHandler);
  } break;
  case DLL_THREAD_ATTACH: {
  } break;
  case DLL_THREAD_DETACH: {
    // the hooks' barrier state of the thread; the hooks it calls from here on run the
    // original functions
    HookLib::TrampolinePool::releaseThreadState();
  } break;
  }

  return TRUE;
}

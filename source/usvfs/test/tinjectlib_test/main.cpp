#include <boost/filesystem.hpp>
#include <boost/type_traits.hpp>
#include <gtest/gtest.h>
#include <injectlib.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>
#include <winapi.h>

using namespace usvfs::shared;
using namespace InjectLib;

#if BOOST_ARCH_X86_64
static const wchar_t INJECT_BIN[] = L"testinject_bin_x64.exe";
#else
static const wchar_t INJECT_BIN[] = L"testinject_bin_x86.exe";
#endif

#if BOOST_ARCH_X86_64
static const wchar_t INJECT_LIB[] = L"testinject_dll_x64.dll";
#else
static const wchar_t INJECT_LIB[] = L"testinject_dll_x86.dll";
#endif

static std::shared_ptr<spdlog::logger> logger()
{
  std::shared_ptr<spdlog::logger> result = spdlog::get("test");
  if (result.get() == nullptr) {
    result = spdlog::stdout_logger_mt("test");
  }
  return result;
}

bool spawn(HANDLE& processHandle, HANDLE& threadHandle)
{
  STARTUPINFO si;
  ::ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);

  PROCESS_INFORMATION pi;
  BOOL success = ::CreateProcess(INJECT_BIN, nullptr, nullptr, nullptr, FALSE,
                                 CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);

  if (!success) {
    throw windows_error("failed to start process");
  }

  processHandle = pi.hProcess;
  threadHandle  = pi.hThread;

  return true;
}

TEST(InjectingTest, InjectionNoInit)
{
  // Verify lib can inject without a init function

  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB));
  ResumeThread(thread);

  DWORD res      = WaitForSingleObject(process, INFINITE);
  DWORD exitCode = NO_ERROR;
  res            = GetExitCodeProcess(process, &exitCode);
  EXPECT_EQ(NOERROR, exitCode);

  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, InjectionSimpleInit)
{
  // Verify lib can inject with a init function with null parameters

  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB, "InitNoParam"));
  ResumeThread(thread);

  DWORD res      = WaitForSingleObject(process, INFINITE);
  DWORD exitCode = NO_ERROR;
  res            = GetExitCodeProcess(process, &exitCode);
  EXPECT_EQ(10001, exitCode);  // used init function exits process with this exit code

  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, InjectionComplexInit)
{
  // Verify lib can inject with a init function with null parameters

  static const WCHAR param[] = L"magic_parameter";
  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB, "InitComplexParam",
                                       reinterpret_cast<LPCVOID>(param),
                                       wcslen(param) * sizeof(WCHAR)));

  ResumeThread(thread);

  DWORD res      = WaitForSingleObject(process, INFINITE);
  DWORD exitCode = NO_ERROR;
  res            = GetExitCodeProcess(process, &exitCode);
  EXPECT_EQ(10002, exitCode);  // used init function exits process with this exit code

  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, StackAlignedForTheCalls)
{
  // The stub runs on the stack the thread had when it was stopped, and that may be
  // aligned to 16 bytes or 8 past it. Both ways the DLL's init function has to be
  // called with the stack aligned (Windows on ARM runs x64 games under emulation,
  // which does not let a misaligned stack pass). The thread of a process created
  // suspended has not run yet, so moving its stack pointer by 8 is harmless.
  for (int shift : {0, 8}) {
    HANDLE process, thread;
    spawn(process, thread);
#if BOOST_ARCH_X86_64
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    ASSERT_TRUE(GetThreadContext(thread, &context));
    context.Rsp -= shift;
    ASSERT_TRUE(SetThreadContext(thread, &context));
#endif
    EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB, "InitStackAligned"));
    ResumeThread(thread);

    WaitForSingleObject(process, 20000);
    DWORD exitCode = 0;
    GetExitCodeProcess(process, &exitCode);
    EXPECT_EQ(10003u, exitCode) << "stack moved by " << shift;

    TerminateProcess(process, 0);
    CloseHandle(process);
    CloseHandle(thread);
  }
}

TEST(InjectingTest, InjectionNoQuitInit)
{
  // Verify lib can inject with a init function with null parameters

  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB, "InitNoQuit"));
  ResumeThread(thread);

  DWORD res      = WaitForSingleObject(process, INFINITE);
  DWORD exitCode = NO_ERROR;
  res            = GetExitCodeProcess(process, &exitCode);
  EXPECT_EQ(0, exitCode);  // expect regular exit from process

  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, InjectionSkipInit)
{
  // verify the skip-on-missing mechanism for init function works

  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB, "__InitInvalid",
                                       nullptr, 0, true));
  ResumeThread(thread);

  DWORD res      = WaitForSingleObject(process, INFINITE);
  DWORD exitCode = NO_ERROR;
  res            = GetExitCodeProcess(process, &exitCode);
  EXPECT_EQ(NOERROR, exitCode);

  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, MissingLibrary)
{
  HANDLE process, thread;
  spawn(process, thread);
  EXPECT_THROW(InjectLib::InjectDLL(process, thread, L"no-such-library-usvfs.dll"),
               std::exception);
  TerminateProcess(process, 0);
  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, ProcessWithoutRights)
{
  HANDLE process, thread;
  spawn(process, thread);
  const DWORD pid = GetProcessId(process);

  // no thread to inject into
  EXPECT_THROW(InjectLib::InjectDLL(process, nullptr, INJECT_LIB), std::exception);

  // a handle that can't allocate memory in the process
  HANDLE noRights = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
  ASSERT_NE(nullptr, noRights);
  EXPECT_THROW(InjectLib::InjectDLL(noRights, thread, INJECT_LIB), std::exception);
  CloseHandle(noRights);

  // one that can allocate but not write
  HANDLE noWrite = OpenProcess(PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION | SYNCHRONIZE,
                               FALSE, pid);
  ASSERT_NE(nullptr, noWrite);
  EXPECT_THROW(InjectLib::InjectDLL(noWrite, thread, INJECT_LIB), std::exception);
  CloseHandle(noWrite);

  TerminateProcess(process, 0);
  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, ThreadThatEnded)
{
  // the process is gone, and its thread's context can't be read any more
  HANDLE process, thread;
  spawn(process, thread);
  TerminateProcess(process, 0);
  WaitForSingleObject(process, 10000);
  EXPECT_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB), std::exception);
  CloseHandle(process);
  CloseHandle(thread);
}

TEST(InjectingTest, FindsTheThreadItself)
{
  // no thread handle: every thread of the process is stopped and the oldest one runs
  // the injection. A process that was just created suspended has its only thread
  // stopped already, so none is a candidate...
  {
    HANDLE process, thread;
    spawn(process, thread);
    EXPECT_NO_THROW(InjectLib::InjectDLL(process, INVALID_HANDLE_VALUE, INJECT_LIB));
    TerminateProcess(process, 0);
    CloseHandle(process);
    CloseHandle(thread);
  }

  // ...and in a running one it is
  {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    wchar_t command[] = L"C:\\Windows\\System32\\ping.exe -n 4 127.0.0.1";
    ASSERT_TRUE(CreateProcessW(nullptr, command, nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    ::Sleep(200);
    EXPECT_NO_THROW(
        InjectLib::InjectDLL(pi.hProcess, INVALID_HANDLE_VALUE, INJECT_LIB, "InitNoQuit"));
    WaitForSingleObject(pi.hProcess, 20000);
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }
}

TEST(InjectingTest, LeavesNoHandles)
{
  // the thread handle opened for the injection is closed again
  auto injectOnce = [] {
    HANDLE process, thread;
    spawn(process, thread);
    EXPECT_NO_THROW(InjectLib::InjectDLL(process, thread, INJECT_LIB));
    TerminateProcess(process, 0);
    WaitForSingleObject(process, 10000);
    CloseHandle(process);
    CloseHandle(thread);
  };
  injectOnce();
  DWORD before = 0, after = 0;
  ASSERT_TRUE(GetProcessHandleCount(GetCurrentProcess(), &before));
  for (int i = 0; i < 5; ++i) {
    injectOnce();
  }
  ASSERT_TRUE(GetProcessHandleCount(GetCurrentProcess(), &after));
  EXPECT_LT(after, before + 3) << before << " -> " << after;
}

TEST(InjectingTest, FailureResumesTheThreads)
{
  // no thread handle and a process handle that can't write the stub: the injection
  // fails, and the threads it stopped to find one run again
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  wchar_t command[] = L"C:\\Windows\\System32\\ping.exe -n 3 127.0.0.1";
  ASSERT_TRUE(CreateProcessW(nullptr, command, nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                             nullptr, nullptr, &si, &pi));
  ::Sleep(200);
  HANDLE noRights = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                pi.dwProcessId);
  ASSERT_NE(nullptr, noRights);
  EXPECT_THROW(InjectLib::InjectDLL(noRights, INVALID_HANDLE_VALUE, INJECT_LIB),
               std::exception);
  CloseHandle(noRights);
  // SuspendThread gives the count before: 0 when nothing left the thread stopped
  EXPECT_EQ(0u, SuspendThread(pi.hThread));
  ResumeThread(pi.hThread);
  TerminateProcess(pi.hProcess, 0);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
}

int main(int argc, char** argv)
{
  auto logger = spdlog::stdout_logger_mt("usvfs");
  logger->set_level(spdlog::level::warn);

  boost::filesystem::path filePath(winapi::wide::getModuleFileName(nullptr));
  SetCurrentDirectoryW(filePath.parent_path().wstring().c_str());

  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

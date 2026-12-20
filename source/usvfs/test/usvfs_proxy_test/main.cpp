// usvfs_proxy: the program that injects the library into a process of the other
// bitness. The tests start it as the library does (an instance, a process and thread
// id, or an executable) and check what happens to the process it is given: this program
// again, in its --proxy-child mode, which reports whether it was hooked and sees a
// virtual file. The proxy runs on a private desktop, so that a message box of the
// system's could not reach the screen.
#include "pch.h"

#include <test_helpers.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <logging.h>
#include <shared_memory.h>
#include <shmlogger.h>
#include <usvfs.h>

#include <gtest/gtest.h>

#include "proxymain.h"

namespace sfs = std::filesystem;

namespace
{

constexpr DWORD TIMEOUT_MS = 60000;
constexpr wchar_t CHILD[]  = L"--proxy-child";

// --proxy-child <virtual file> <result file> [--attached]: with --attached it says it
// runs (<result file>.ready) and waits to be hooked, as a program that already runs
// does
int child(const wchar_t* virtualFile, const wchar_t* resultFile, bool attached)
{
  const auto isHooked = [] {
    return ::GetModuleHandleW(L"usvfs_x64.dll") != nullptr ||
           ::GetModuleHandleW(L"usvfs_x86.dll") != nullptr;
  };
  const auto isVisible = [&] {
    return ::GetFileAttributesW(virtualFile) != INVALID_FILE_ATTRIBUTES;
  };
  const sfs::path result(resultFile);
  if (attached) {
    std::ofstream(sfs::path(result.native() + L".ready")) << "ready";
    const ULONGLONG until = ::GetTickCount64() + TIMEOUT_MS;
    while (!(isHooked() && isVisible()) && ::GetTickCount64() < until) {
      ::Sleep(20);
    }
  }
  const bool hooked  = isHooked();
  const bool visible = isVisible();
  // written aside and renamed: the test reads it as soon as it is there
  const sfs::path part = result.native() + L".part";
  {
    std::ofstream out(part);
    out << (hooked ? "hooked" : "plain") << " " << (visible ? "visible" : "missing");
  }
  sfs::rename(part, result);
  return 0;
}

class ProxyTest : public testing::Test
{
public:
  void SetUp() override
  {
    // the library's logger first: it creates a queue of its own the first time, and
    // the proxy must find the one read here
    usvfsInitLogging();
    SHMLogger::create("usvfs");

    m_folder = test::path_of_test_temp() / "usvfs_proxy_test";
    sfs::remove_all(m_folder);
    sfs::create_directories(m_folder / "real");
    sfs::create_directories(m_folder / "game");
    std::ofstream(m_folder / "real" / "source.txt") << "from the mod";
    m_virtual = m_folder / "game" / "virtual.txt";

    m_instance = "usvfs_proxy_test_" + std::to_string(::GetCurrentProcessId()) + "_" +
                 std::to_string(++s_instances);
  }

  void TearDown() override
  {
    if (m_connected) {
      usvfsClearExecutableBlacklist();
      usvfsDisconnectVFS();
    }
    drain();
    SHMLogger::free();
    // a program the proxy started and left behind (suspended, if the proxy ended early)
    // ends with the test
    if (m_job != nullptr) {
      ::CloseHandle(m_job);
      m_job = nullptr;
    }
    std::error_code ec;
    sfs::remove_all(m_folder, ec);
  }

  // a virtual file system with one file in it
  void createVfs()
  {
    std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> parameters{
        usvfsCreateParameters(), &usvfsFreeParameters};
    usvfsSetInstanceName(parameters.get(), m_instance.c_str());
    usvfsSetCrashDumpType(parameters.get(), CrashDumpsType::None);
    ASSERT_TRUE(usvfsCreateVFS(parameters.get()));
    m_connected = true;
    ASSERT_TRUE(usvfsVirtualLinkFile((m_folder / "real" / "source.txt").c_str(),
                                     m_virtual.c_str(), 0));
    char name[256] = {};
    usvfsGetCurrentVFSName(name, sizeof(name));
    m_vfs = name;
  }

  static sfs::path self()
  {
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
  }

  std::wstring childArguments(const sfs::path& result) const
  {
    return std::wstring(CHILD) + L" " + test::quoted_path(m_virtual) + L" " +
           test::quoted_path(result);
  }

  PROCESS_INFORMATION startChild(const sfs::path& result, DWORD flags,
                                 const std::wstring& more = {})
  {
    std::wstring line =
        test::quoted_path(self()) + L" " + childArguments(result) + more;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    EXPECT_TRUE(::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE,
                                 flags | CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                                 &process));
    return process;
  }

  PROCESS_INFORMATION startSuspendedChild(const sfs::path& result)
  {
    return startChild(result, CREATE_SUSPENDED);
  }

  // runs the proxy to its end, reading its log meanwhile; returns its exit code
  DWORD runProxy(const std::wstring& arguments)
  {
    const sfs::path exe = test::path_of_test_bin().parent_path().parent_path() / "bin" /
                          test::platform_dependant_executable("usvfs_proxy");
    std::wstring line = test::quoted_path(exe) + L" " + arguments;

    HDESK desktop = ::CreateDesktopW(L"usvfs_proxy_test", nullptr, nullptr, 0,
                                     GENERIC_ALL, nullptr);
    EXPECT_NE(nullptr, desktop);
    if (desktop == nullptr) {
      return static_cast<DWORD>(-1);
    }
    wchar_t desktopName[] = L"usvfs_proxy_test";
    STARTUPINFOW startup{sizeof(startup)};
    startup.lpDesktop = desktopName;
    PROCESS_INFORMATION process{};
    DWORD code         = static_cast<DWORD>(-1);
    const BOOL started = ::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE,
                                          CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                                          nullptr, &startup, &process);
    EXPECT_TRUE(started) << "the proxy didn't start: " << ::GetLastError();
    if (started) {
      // the job takes the processes the proxy starts too
      if (m_job == nullptr) {
        m_job = ::CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        EXPECT_TRUE(::SetInformationJobObject(m_job, JobObjectExtendedLimitInformation,
                                              &limits, sizeof(limits)));
      }
      EXPECT_TRUE(::AssignProcessToJobObject(m_job, process.hProcess));
      ::ResumeThread(process.hThread);
      const ULONGLONG until = ::GetTickCount64() + TIMEOUT_MS;
      while (::WaitForSingleObject(process.hProcess, 20) == WAIT_TIMEOUT) {
        drain();
        if (::GetTickCount64() > until) {
          ADD_FAILURE() << "the proxy didn't end";
          ::TerminateProcess(process.hProcess, 99);
          ::WaitForSingleObject(process.hProcess, 5000);
          break;
        }
      }
      ::GetExitCodeProcess(process.hProcess, &code);
      ::CloseHandle(process.hThread);
      ::CloseHandle(process.hProcess);
    }
    ::CloseDesktop(desktop);
    drain();
    return code;
  }

  // what a child wrote, once it is there
  std::string result(const sfs::path& file)
  {
    const ULONGLONG until = ::GetTickCount64() + TIMEOUT_MS;
    while (!sfs::exists(file) && ::GetTickCount64() < until) {
      drain();
      ::Sleep(20);
    }
    std::ifstream in(file);
    std::string text;
    std::getline(in, text);
    return text;
  }

  // resumes the child, waits for it and returns what it saw
  std::string finish(PROCESS_INFORMATION& process, const sfs::path& file)
  {
    ::ResumeThread(process.hThread);
    const ULONGLONG until = ::GetTickCount64() + TIMEOUT_MS;
    while (::WaitForSingleObject(process.hProcess, 20) == WAIT_TIMEOUT) {
      drain();
      if (::GetTickCount64() > until) {
        ADD_FAILURE() << "the child didn't end";
        ::TerminateProcess(process.hProcess, 99);
        break;
      }
    }
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    return result(file);
  }

  void drain()
  {
    if (!SHMLogger::isInstantiated()) {
      return;
    }
    char line[1024];
    while (SHMLogger::instance().tryGet(line, sizeof(line))) {
      m_log += line;
      m_log += '\n';
    }
  }

  bool logged(const std::string& text) const
  {
    return m_log.find(text) != std::string::npos;
  }

  std::wstring instanceArgument() const
  {
    return L"--instance " + std::wstring(m_vfs.begin(), m_vfs.end());
  }

  static inline int s_instances = 0;

  sfs::path m_folder;
  sfs::path m_virtual;
  std::string m_instance;
  std::string m_vfs;
  std::string m_log;
  HANDLE m_job     = nullptr;
  bool m_connected = false;
};

TEST_F(ProxyTest, WithoutAnInstanceItLogsThatAndFails)
{
  EXPECT_EQ(1u, runProxy(L"--pid 1"));
  EXPECT_TRUE(logged("argument missing instance")) << m_log;
}

TEST_F(ProxyTest, NeedsAnExecutableOrAProcess)
{
  EXPECT_EQ(1u, runProxy(L"--instance usvfs_proxy_test_unused"));
  EXPECT_TRUE(logged("not all required settings set")) << m_log;
}

TEST_F(ProxyTest, LogsAnInstanceThatDoesNotExist)
{
  // a failure ends with 1: injectProcess() logs it as an error
  EXPECT_EQ(1u, runProxy(L"--instance usvfs_proxy_test_missing --pid 1"));
  EXPECT_TRUE(logged("unhandled exception")) << m_log;
}

TEST_F(ProxyTest, LogsAnArgumentThatIsNotANumber)
{
  EXPECT_EQ(1u, runProxy(L"--instance usvfs_proxy_test_unused --pid here"));
  EXPECT_TRUE(logged("unhandled exception")) << m_log;
}

TEST_F(ProxyTest, RefusesSharedMemoryThatIsDamaged)
{
  namespace bi = boost::interprocess;
  usvfs::shared::SharedMemoryT memory(bi::create_only, m_instance.c_str(), 64 * 1024);
  // the allocator counts the bytes in use in its header, at the start of the segment
  // manager, in 32 bits here: found as the number an allocation raises from 0 by about
  // its size, then set past the segment's size
  auto* words = reinterpret_cast<uint32_t*>(memory.get_segment_manager());
  std::array<uint32_t, 32> before{};
  std::copy(words, words + before.size(), before.begin());
  ASSERT_NE(nullptr, memory.allocate(1024));
  size_t at = 0;
  while (at < before.size() &&
         !(before[at] == 0 && words[at] >= 1024 && words[at] < 1100)) {
    ++at;
  }
  ASSERT_LT(at, before.size());
  ASSERT_TRUE(memory.check_sanity());
  words[at] = UINT32_MAX;
  ASSERT_FALSE(memory.check_sanity());

  const std::wstring name(m_instance.begin(), m_instance.end());
  EXPECT_EQ(1u, runProxy(L"--instance " + name + L" --pid 1"));
  EXPECT_TRUE(logged("failed to connect to vfs")) << m_log;
}

TEST_F(ProxyTest, RefusesSharedMemoryWithoutTheConfiguration)
{
  namespace bi = boost::interprocess;
  usvfs::shared::SharedMemoryT memory(bi::create_only, m_instance.c_str(), 64 * 1024);

  const std::wstring name(m_instance.begin(), m_instance.end());
  EXPECT_EQ(1u, runProxy(L"--instance " + name + L" --pid 1"));
  EXPECT_TRUE(logged("failed to open shared configuration")) << m_log;
}

TEST_F(ProxyTest, InjectsAProcessThroughItsThread)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  const sfs::path file        = m_folder / "thread.txt";
  PROCESS_INFORMATION process = startSuspendedChild(file);

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --pid " +
                         std::to_wstring(process.dwProcessId) + L" --tid " +
                         std::to_wstring(process.dwThreadId)));
  EXPECT_EQ("hooked visible", finish(process, file)) << m_log;
}

TEST_F(ProxyTest, InjectsARunningProcessThroughOneOfItsThreads)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  const sfs::path file        = m_folder / "running.txt";
  PROCESS_INFORMATION process = startChild(file, 0, L" --attached");
  const sfs::path ready       = file.native() + L".ready";
  const ULONGLONG until       = ::GetTickCount64() + TIMEOUT_MS;
  while (!sfs::exists(ready) && ::GetTickCount64() < until) {
    ::Sleep(20);
  }
  EXPECT_TRUE(sfs::exists(ready));

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --pid " +
                         std::to_wstring(process.dwProcessId)));
  // finish() resumes the main thread, which changes nothing: it runs
  EXPECT_EQ("hooked visible", finish(process, file)) << m_log;
}

TEST_F(ProxyTest, LeavesABlacklistedProcessAlone)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  usvfsBlacklistExecutable(self().filename().c_str());
  const sfs::path file        = m_folder / "blacklisted.txt";
  PROCESS_INFORMATION process = startSuspendedChild(file);

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --pid " +
                         std::to_wstring(process.dwProcessId) + L" --tid " +
                         std::to_wstring(process.dwThreadId)));
  EXPECT_EQ("plain missing", finish(process, file));
  EXPECT_TRUE(logged("as application is blacklisted")) << m_log;
}

TEST_F(ProxyTest, StartsAnExecutableHooked)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  const sfs::path file = m_folder / "started.txt";

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --executable " +
                         test::quoted_path(self()) + L" " + childArguments(file)));
  EXPECT_EQ("hooked visible", result(file)) << m_log;
}

TEST_F(ProxyTest, StartsABlacklistedExecutableUnhooked)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  usvfsBlacklistExecutable(self().filename().c_str());
  const sfs::path file = m_folder / "unhooked.txt";

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --executable " +
                         test::quoted_path(self()) + L" " + childArguments(file)));
  EXPECT_EQ("plain missing", result(file));
  EXPECT_TRUE(logged("as application is blacklisted")) << m_log;
}

TEST_F(ProxyTest, FailsForAnExecutableThatCannotStart)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());

  EXPECT_EQ(1u, runProxy(instanceArgument() + L" --executable " +
                         test::quoted_path(m_folder / "no such program.exe")));
}

// the queue can't be opened: one that a Mod Organizer run as administrator left
// behind, for one without those rights
TEST_F(ProxyTest, InjectsWithoutALog)
{
  ASSERT_NO_FATAL_FAILURE(createVfs());
  const sfs::path file        = m_folder / "nolog.txt";
  PROCESS_INFORMATION process = startSuspendedChild(file);
  SHMLogger::free();

  EXPECT_EQ(0u, runProxy(instanceArgument() + L" --pid " +
                         std::to_wstring(process.dwProcessId) + L" --tid " +
                         std::to_wstring(process.dwThreadId)));
  EXPECT_EQ("hooked visible", finish(process, file));
  EXPECT_EQ("", m_log);
}

TEST_F(ProxyTest, ShowsNoMessageWithoutALog)
{
  // in this process the log queue is open already, so opening it again fails
  EXPECT_EQ(1, proxytest::runProxyMain({}));
  spdlog::drop("usvfs");
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
  if (argc >= 4 && std::wstring(argv[1]) == CHILD) {
    return child(argv[2], argv[3], argc > 4);
  }

  const auto dllPath =
      test::path_of_usvfs_lib(test::platform_dependant_executable("usvfs", "dll"));
  test::ScopedLoadLibrary loadDll(dllPath.c_str());
  if (!loadDll) {
    std::wcerr << L"failed to load usvfs dll: " << dllPath.c_str() << L", "
               << ::GetLastError() << std::endl;
    return 1;
  }
  // the proxy program imports the library, and has no copy of it beside itself
  std::wstring path(32767, L'\0');
  path.resize(
      ::GetEnvironmentVariableW(L"PATH", path.data(), static_cast<DWORD>(path.size())));
  ::SetEnvironmentVariableW(L"PATH",
                            (dllPath.parent_path().native() + L";" + path).c_str());

  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

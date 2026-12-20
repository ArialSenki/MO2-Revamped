#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <thread>

#include <gtest/gtest.h>

#include <gtest_utils.h>
#include <test_helpers.h>
#include <usvfs.h>

#include "usvfs_global_test_fixture.h"

namespace
{
// creates the file, and the folders above it
void touch(const std::filesystem::path& p, const char* content = "x");
}  // namespace

TEST_F(UsvfsGlobalTest, BasicTest)
{
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, BoostFilesystemTest)
{
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, RedFileSystemTest)
{
  SetUpOverwrite(true);
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

// MinHook's way of installing hooks (suspend, close a handle, resume) never hangs on
// a usvfs lock; the checks are in CloseWhileFrozenTest in usvfs_global_test.cpp
TEST_F(UsvfsGlobalTest, CloseWhileFrozenTest)
{
  ASSERT_EQ(0, Run());
}

TEST_F(UsvfsGlobalTest, SkipFilesTest)
{
  SetUpOverwrite(true);

  usvfsAddSkipFileSuffix(L".skip");

  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

// the kernel32 hooks called with every variant and failure; the checks are made in the
// hooked process (see ApiSurfaceTest in usvfs_global_test.cpp), the files that it
// creates land in overwrite
TEST_F(UsvfsGlobalTest, ApiSurfaceTest)
{
  // a mapped folder whose path is longer than MAX_PATH, with a short real folder
  const auto elsewhere = ActualFolder() / "elsewhere";
  touch(elsewhere / "in-the-long-folder.txt");
  AddFolderLink(elsewhere, ActualFolder() / "data" / std::wstring(220, L'l'));
  SetUpOverwrite(true);
  ASSERT_EQ(0, Run());
  // a CREATE_NEW on a file that only the mods have failed, instead of creating it in
  // the real folder
  EXPECT_FALSE(std::filesystem::exists(ActualFolder() / "data" / "mod.txt"));
  // a folder or a file inside a file failed (CreateDirectoryW, NtCreateFile and
  // CreateFileW), without making folders named like the files in overwrite; the
  // folders that could be made are there
  const auto overwrite = ActualFolder() / "overwrite";
  EXPECT_FALSE(std::filesystem::exists(overwrite / "mod.txt"));
  EXPECT_FALSE(std::filesystem::exists(overwrite / "real.txt"));
  EXPECT_FALSE(std::filesystem::exists(overwrite / "docs" / "doc.txt"));
  EXPECT_TRUE(std::filesystem::is_directory(overwrite / "docs" / "sub"));
  EXPECT_TRUE(std::filesystem::is_directory(overwrite / "gone1" / "gone2" / "gone3"));}

// a mod on another drive than the data folder and the overwrite: moving its files makes
// usvfs copy across drives (and use the shell for folders); see CrossDriveTest in
// usvfs_global_test.cpp
TEST_F(UsvfsGlobalTest, CrossDriveTest)
{
  const auto mod = std::filesystem::temp_directory_path() / "usvfs-crossdrive-mod";
  if (mod.root_name() == ActualFolder().root_name()) {
    GTEST_SKIP() << "the temporary folder and the test folder are on the same drive";
  }
  std::filesystem::remove_all(mod);
  std::filesystem::create_directories(mod);
  for (const char* name : {"x.txt", "y.txt", "z.txt", "w.txt", "v.txt", "u.txt"}) {
    std::ofstream(mod / name) << "x";
  }
  for (const char* dir : {"dir1", "dir2", "dir3", "dir4"}) {
    std::filesystem::create_directories(mod / dir);
    std::ofstream(mod / dir / "in.txt") << "x";
  }

  AddMod(mod);
  SetUpOverwrite(true);
  const int result = Run();
  std::filesystem::remove_all(mod);
  ASSERT_EQ(0, result);
}

// what a hooked process does when it starts: crash dumps switched on (the vectored
// exception handler), a delay, and libraries to load first (a good one, a file that is
// not a library and one that is not there)
TEST_F(UsvfsGlobalTest, InitOptionsTest)
{
  const auto root = ActualFolder();
  std::filesystem::create_directories(root / "libs");
  std::filesystem::copy_file("C:\\Windows\\System32\\version.dll", root / "libs" / "forced.dll");
  std::ofstream(root / "libs" / "broken.dll") << "not a library";
  // the program the fixture starts, which has the same bitness as this one
  const auto program = test::path_of_test_bin(
      test::platform_dependant_executable("usvfs_global_test", "exe"));
  for (const char* lib : {"forced.dll", "broken.dll", "absent.dll"}) {
    usvfsForceLoadLibrary(program.filename().c_str(), (root / "libs" / lib).c_str());
  }

  {
    std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> p(
        usvfsCreateParameters(), &usvfsFreeParameters);
    usvfsSetLogLevel(p.get(), LogLevel::Debug);
    usvfsSetCrashDumpType(p.get(), CrashDumpsType::Mini);
    usvfsSetCrashDumpPath(p.get(), (root / "dumps").string().c_str());
    usvfsSetProcessDelay(p.get(), 50);
    usvfsUpdateParameters(p.get());
  }

  SetUpOverwrite(true);
  const int result = Run();

  usvfsClearLibraryForceLoads();
  {
    std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> p(
        usvfsCreateParameters(), &usvfsFreeParameters);
    usvfsSetCrashDumpType(p.get(), CrashDumpsType::None);
    usvfsSetCrashDumpPath(p.get(), "");
    usvfsUpdateParameters(p.get());
  }
  ASSERT_EQ(0, result);
}

// the test program's own file mapped to another file: a current folder that does not
// exist is taken from where the program is mapped to
TEST_F(UsvfsGlobalTest, RemappedProgramTest)
{
  const auto other = ActualFolder() / "elsewhere" / "program.exe";
  touch(other);
  AddFileLink(other, test::path_of_test_bin(
                         test::platform_dependant_executable("usvfs_global_test", "exe")));
  SetUpOverwrite(true);
  ASSERT_EQ(0, Run());
}

// names that are not ASCII and a DLL in a mod: listed, matched against patterns and
// loaded by the hooked process, which asks the DLL for its name
TEST_F(UsvfsGlobalTest, ModuleAndListingTest)
{
  const auto mod = ActualFolder() / "mods" / "mod1";
  std::filesystem::create_directories(mod / "docs");
  std::ofstream(mod / (std::wstring(L"\x00fc") + L"n" + L"\x00ef" + L".txt")) << "x";
  std::ofstream(mod / "plain.txt") << "x";
  std::ofstream(mod / "other.dat") << "x";
  std::ofstream(mod / "docs" / "a.txt") << "x";
  // enough in the real folder and in the mod that a small buffer holds only a few
  for (int i = 0; i < 25; ++i) {
    touch(ActualFolder() / "data" / ("real_file_" + std::to_string(i) + ".txt"));
    touch(mod / ("mapped_file_" + std::to_string(i) + ".txt"));
  }
  std::filesystem::copy_file("C:\\Windows\\System32\\version.dll", mod / "vdll.dll");
  SetUpOverwrite(true);
  ASSERT_EQ(0, Run());
}

namespace
{
void touch(const std::filesystem::path& p, const char* content)
{
  std::filesystem::create_directories(p.parent_path());
  std::ofstream(p) << content;
}

BOOL WINAPI stopAfterTwo(size_t linked, void*)
{
  return linked < 2;
}

BOOL WINAPI keepGoing(size_t, void* count)
{
  ++*static_cast<size_t*>(count);
  return TRUE;
}
}  // namespace

// the exported functions of usvfs called from the controlling process: links with
// every flag, skips, the batch call with its progress callback, dumps and parameters
TEST_F(UsvfsGlobalTest, ApiLinksTest)
{
  const auto root = ActualFolder();
  touch(root / "src1" / "a.txt");
  touch(root / "src1" / "sub" / "b.txt");
  touch(root / "src1" / "skipdir" / "z.txt");
  touch(root / "src1" / "skipme.skip");
  touch(root / "src2" / "c.txt");
  touch(root / "src3" / "d.txt");
  std::filesystem::create_directories(root / "dst");
  std::filesystem::create_directories(root / "empty");

  usvfsClearVirtualMappings();

  // single files
  EXPECT_TRUE(usvfsVirtualLinkFile((root / "src1" / "a.txt").c_str(),
                                   (root / "dst" / "a.txt").c_str(), 0));
  EXPECT_FALSE(usvfsVirtualLinkFile((root / "src1" / "a.txt").c_str(),
                                    (root / "dst" / "a.txt").c_str(),
                                    LINKFLAG_FAILIFEXISTS));
  EXPECT_TRUE(usvfsVirtualLinkFile((root / "src1" / "a.txt").c_str(),
                                   (root / "dst" / "a.txt").c_str(), 0));
  EXPECT_FALSE(usvfsVirtualLinkFile((root / "src1" / "a.txt").c_str(),
                                    (root / "nowhere" / "deep" / "a.txt").c_str(), 0));
  EXPECT_EQ(static_cast<DWORD>(ERROR_PATH_NOT_FOUND), GetLastError());

  usvfsAddSkipFileSuffix(L".skip");
  EXPECT_TRUE(usvfsVirtualLinkFile((root / "src1" / "skipme.skip").c_str(),
                                   (root / "dst" / "skipme.skip").c_str(), 0));
  EXPECT_FALSE(usvfsVirtualLinkFile((root / "src1" / "skipme.skip").c_str(),
                                    (root / "dst" / "skipme.skip").c_str(),
                                    LINKFLAG_FAILIFSKIPPED));

  // folders: recursive, skipping a folder, failing on a skipped file
  usvfsAddSkipDirectory(L"skipdir");
  EXPECT_FALSE(usvfsVirtualLinkDirectoryStatic((root / "src1").c_str(),
                                               (root / "dst").c_str(),
                                               LINKFLAG_RECURSIVE | LINKFLAG_FAILIFSKIPPED));
  EXPECT_TRUE(usvfsVirtualLinkDirectoryStatic(
      (root / "src1").c_str(), (root / "dst").c_str(),
      LINKFLAG_RECURSIVE | LINKFLAG_CREATETARGET | LINKFLAG_MONITORCHANGES));
  // the files are in the tree already, so this one reports a failure
  usvfsVirtualLinkDirectoryStatic((root / "src1").c_str(), (root / "dst").c_str(),
                                  LINKFLAG_RECURSIVE | LINKFLAG_FAILIFEXISTS);
  // a folder that is on the disk where it would be linked is not linked over it
  std::filesystem::create_directories(root / "dst" / "sub");
  usvfsVirtualLinkDirectoryStatic((root / "src1").c_str(), (root / "dst").c_str(),
                                  LINKFLAG_RECURSIVE | LINKFLAG_FAILIFEXISTS);
  // nothing to add or clear
  usvfsAddSkipFileSuffix(L"");
  usvfsAddSkipDirectory(L"");
  EXPECT_TRUE(usvfsVirtualLinkDirectoryStatic((root / "empty").c_str(),
                                              (root / "dst" / "empty").c_str(), 0));
  usvfsVirtualLinkDirectoryStatic((root / "no-such-source").c_str(),
                                  (root / "dst").c_str(), LINKFLAG_RECURSIVE);
  usvfsClearSkipDirectories();
  usvfsClearSkipFileSuffixes();

  // the batch call: results, progress, a stop, bad arguments
  const std::filesystem::path s1 = root / "src1", s2 = root / "src2", s3 = root / "src3",
                              d = root / "dst";
  const usvfsDirectoryLink links[] = {
      {s1.c_str(), d.c_str(), LINKFLAG_RECURSIVE},
      {s2.c_str(), d.c_str(), LINKFLAG_RECURSIVE},
      {s3.c_str(), d.c_str(), LINKFLAG_RECURSIVE},
  };
  BOOL results[3] = {};
  size_t progress = 0;
  EXPECT_TRUE(usvfsVirtualLinkDirectoriesStatic(links, 3, results, keepGoing, &progress));
  EXPECT_EQ(3u, progress);
  EXPECT_TRUE(results[0] && results[1] && results[2]);
  EXPECT_TRUE(usvfsVirtualLinkDirectoriesStatic(links, 3, nullptr, nullptr, nullptr));
  EXPECT_FALSE(usvfsVirtualLinkDirectoriesStatic(links, 3, results, stopAfterTwo, nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_CANCELLED), GetLastError());
  EXPECT_FALSE(usvfsVirtualLinkDirectoriesStatic(nullptr, 3, nullptr, nullptr, nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_INVALID_PARAMETER), GetLastError());
  EXPECT_TRUE(usvfsVirtualLinkDirectoriesStatic(nullptr, 0, nullptr, nullptr, nullptr));
  EXPECT_TRUE(usvfsVirtualLinkDirectoriesStatic(links, 1, results, nullptr, nullptr));

  // the dump: size query, a buffer too small, a buffer big enough
  size_t size = 0;
  EXPECT_FALSE(usvfsCreateVFSDump(nullptr, &size));
  EXPECT_GT(size, 0u);
  std::string buffer(size + 1, '\0');
  size_t need = size;
  EXPECT_TRUE(usvfsCreateVFSDump(buffer.data(), &need));
  size_t smallSize = 4;
  char tiny[4] = {};
  EXPECT_FALSE(usvfsCreateVFSDump(tiny, &smallSize));

  // names of files that are close to the ones that go into the inverse tree
  for (const char* name : {"a", "ab", "x.e", "x.ex", "x.exe", "x.EXE", "x.dll", "x.DLL",
                           "x.dl", "x.dlx", "x.exf", "exe", ".exe", "long-name.dll"}) {
    touch(root / "ext" / name);
    usvfsVirtualLinkFile((root / "ext" / name).c_str(), (root / "dst" / name).c_str(), 0);
  }

  // a folder whose path is longer than MAX_PATH
  {
    std::filesystem::path deepPath = root;
    for (int i = 0; i < 30; ++i)
      deepPath /= L"deep-folder-" + std::to_wstring(i);
    const std::wstring deep = deepPath.native();
    const std::wstring longPrefix = L"\\\\?\\";
    std::filesystem::create_directories(longPrefix + deep);
    std::ofstream(longPrefix + deep + L"\\in-the-deep.txt") << "x";
    // linked from the folder that sits at the start of it
    usvfsVirtualLinkDirectoryStatic((root / L"deep-folder-0").c_str(),
                                    (root / "dst").c_str(), LINKFLAG_RECURSIVE);
    // and from a path that is already long
    const std::wstring longSource = deepPath.parent_path().native();
    usvfsVirtualLinkDirectoryStatic(longSource.c_str(), (root / "dst").c_str(),
                                    LINKFLAG_RECURSIVE);
    std::filesystem::remove_all(longPrefix + (root / "deep-folder-0").native());
  }

  // the batch with a skipped file, a skipped folder and a failure on skip
  usvfsAddSkipFileSuffix(L".skip");
  usvfsAddSkipDirectory(L"skipdir");
  touch(root / "src2" / "again.skip");
  touch(root / "src2" / "skipdir" / "no.txt");
  const usvfsDirectoryLink skipLinks[] = {
      {s2.c_str(), d.c_str(), LINKFLAG_RECURSIVE | LINKFLAG_FAILIFSKIPPED},
      {s3.c_str(), d.c_str(), LINKFLAG_RECURSIVE | LINKFLAG_FAILIFEXISTS},
      {s2.c_str(), d.c_str(), LINKFLAG_RECURSIVE},
  };
  usvfsVirtualLinkDirectoriesStatic(skipLinks, 3, results, nullptr, nullptr);
  usvfsClearSkipFileSuffixes();
  usvfsClearSkipDirectories();

  usvfsReserveVirtualMappings(50);
  usvfsReserveVirtualMappings(0);
  usvfsClearVirtualMappings();
}

TEST_F(UsvfsGlobalTest, ApiStateTest)
{
  // lists of processes
  size_t count = 0;
  EXPECT_FALSE(usvfsGetVFSProcessList(nullptr, nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_INVALID_PARAMETER), GetLastError());
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, nullptr));
  std::vector<DWORD> pids(16);
  count = pids.size();
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, pids.data()));
  EXPECT_FALSE(usvfsGetVFSProcessList2(nullptr, nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_INVALID_PARAMETER), GetLastError());
  DWORD* list = nullptr;
  EXPECT_TRUE(usvfsGetVFSProcessList2(&count, &list));
  std::free(list);

  // a process that ended is dropped from the list: run a hooked cmd and look again
  {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"C:\\Windows\\System32\\cmd.exe /c exit 0";
    ASSERT_TRUE(usvfsCreateProcessHooked(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                         0, nullptr, nullptr, &si, &pi));
    WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    count = 0;
    EXPECT_TRUE(usvfsGetVFSProcessList(&count, nullptr));
    EXPECT_TRUE(usvfsGetVFSProcessList2(&count, &list));
    std::free(list);

    // blacklisted: starts but is not injected; suspended start is left suspended
    usvfsBlacklistExecutable(L"cmd.exe");
    std::wstring cmd2 = L"C:\\Windows\\System32\\cmd.exe /c exit 0";
    PROCESS_INFORMATION pi2{};
    ASSERT_TRUE(usvfsCreateProcessHooked(nullptr, cmd2.data(), nullptr, nullptr, FALSE,
                                         CREATE_SUSPENDED, nullptr, nullptr, &si,
                                         &pi2));
    ResumeThread(pi2.hThread);
    WaitForSingleObject(pi2.hProcess, 30000);
    CloseHandle(pi2.hProcess);
    CloseHandle(pi2.hThread);
    // matched by the application name rather than the command line
    usvfsBlacklistExecutable(L"cmd.exe");
    {
      std::wstring plain = L"cmd.exe /c exit 0";
      PROCESS_INFORMATION pib{};
      ASSERT_TRUE(usvfsCreateProcessHooked(L"C:\\Windows\\System32\\cmd.exe", plain.data(),
                                           nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                           &si, &pib));
      WaitForSingleObject(pib.hProcess, 30000);
      CloseHandle(pib.hProcess);
      CloseHandle(pib.hThread);
    }
    usvfsClearExecutableBlacklist();

    // a 32-bit program: injected through the proxy, which this 64-bit-only build may
    // not have; either way the call ends
    {
      std::wstring wow = L"C:\\Windows\\SysWOW64\\cmd.exe /c exit 0";
      PROCESS_INFORMATION piw{};
      if (usvfsCreateProcessHooked(nullptr, wow.data(), nullptr, nullptr, FALSE, 0,
                                   nullptr, nullptr, &si, &piw)) {
        WaitForSingleObject(piw.hProcess, 30000);
        CloseHandle(piw.hProcess);
        CloseHandle(piw.hThread);
      }
    }

    // one that can't start
    std::wstring bad = L"no-such-program-usvfs.exe";
    PROCESS_INFORMATION pi3{};
    SetLastError(0);
    EXPECT_FALSE(usvfsCreateProcessHooked(nullptr, bad.data(), nullptr, nullptr, FALSE,
                                          0, nullptr, nullptr, &si, &pi3));
    // the error of the failed start reaches the caller (MO2 offers to restart as
    // administrator on ERROR_ELEVATION_REQUIRED)
    EXPECT_EQ(static_cast<DWORD>(ERROR_FILE_NOT_FOUND), GetLastError());

    // injecting leaves no handles behind in the process that starts the programs
    {
      auto runOnce = [&] {
        std::wstring c = L"C:\\Windows\\System32\\cmd.exe /c exit 0";
        PROCESS_INFORMATION p{};
        ASSERT_TRUE(usvfsCreateProcessHooked(nullptr, c.data(), nullptr, nullptr, FALSE,
                                             0, nullptr, nullptr, &si, &p));
        WaitForSingleObject(p.hProcess, 30000);
        CloseHandle(p.hProcess);
        CloseHandle(p.hThread);
      };
      runOnce();
      DWORD before = 0, after = 0;
      ASSERT_TRUE(GetProcessHandleCount(GetCurrentProcess(), &before));
      for (int i = 0; i < 6; ++i) {
        runOnce();
      }
      ASSERT_TRUE(GetProcessHandleCount(GetCurrentProcess(), &after));
      EXPECT_LT(after, before + 3) << before << " -> " << after;
    }
  }

  // lists of processes while a hooked one runs
  {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring ping = L"C:\\Windows\\System32\\ping.exe -n 3 127.0.0.1";
    ASSERT_TRUE(usvfsCreateProcessHooked(nullptr, ping.data(), nullptr, nullptr, FALSE,
                                         CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    ::Sleep(700);
    size_t running = 0;
    DWORD ids[8]   = {};
    EXPECT_TRUE(usvfsGetVFSProcessList(&running, nullptr));
    running = 8;
    EXPECT_TRUE(usvfsGetVFSProcessList(&running, ids));
    size_t none = 0;
    EXPECT_TRUE(usvfsGetVFSProcessList(&none, ids));  // room for none of them
    DWORD* alive = nullptr;
    size_t aliveCount = 0;
    EXPECT_TRUE(usvfsGetVFSProcessList2(&aliveCount, &alive));
    std::free(alive);
    WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }

  // forced libraries, names, version, debug dump, log queue
  usvfsForceLoadLibrary(L"game.exe", L"C:\\x\\y.dll");
  usvfsClearLibraryForceLoads();
  char name[256] = {};
  usvfsGetCurrentVFSName(name, sizeof(name));
  EXPECT_NE('\0', name[0]);
  EXPECT_NE(nullptr, usvfsVersionString());
  usvfsPrintDebugInfo();
  char message[1024] = {};
  usvfsGetLogMessages(message, sizeof(message), false);

  // parameters at every level and dump type
  for (auto level : {LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error}) {
    for (auto dump : {CrashDumpsType::None, CrashDumpsType::Mini, CrashDumpsType::Data,
                      CrashDumpsType::Full}) {
      std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> p(
          usvfsCreateParameters(), &usvfsFreeParameters);
      usvfsSetLogLevel(p.get(), level);
      usvfsSetCrashDumpType(p.get(), dump);
      usvfsSetCrashDumpPath(p.get(), "");
      usvfsSetProcessDelay(p.get(), 0);
      usvfsUpdateParameters(p.get());
    }
  }
}

// the parameters object: copies, the null guards of every setter, names of the values
TEST_F(UsvfsGlobalTest, ApiParametersTest)
{
  EXPECT_STREQ("debug", usvfsLogLevelToString(LogLevel::Debug));
  EXPECT_STREQ("info", usvfsLogLevelToString(LogLevel::Info));
  EXPECT_STREQ("warning", usvfsLogLevelToString(LogLevel::Warning));
  EXPECT_STREQ("error", usvfsLogLevelToString(LogLevel::Error));
  EXPECT_STREQ("unknown", usvfsLogLevelToString(static_cast<LogLevel>(99)));
  EXPECT_STREQ("none", usvfsCrashDumpTypeToString(CrashDumpsType::None));
  EXPECT_STREQ("mini", usvfsCrashDumpTypeToString(CrashDumpsType::Mini));
  EXPECT_STREQ("data", usvfsCrashDumpTypeToString(CrashDumpsType::Data));
  EXPECT_STREQ("full", usvfsCrashDumpTypeToString(CrashDumpsType::Full));
  EXPECT_STREQ("unknown", usvfsCrashDumpTypeToString(static_cast<CrashDumpsType>(99)));

  // every setter ignores a null object
  usvfsSetInstanceName(nullptr, "x");
  usvfsSetDebugMode(nullptr, TRUE);
  usvfsSetLogLevel(nullptr, LogLevel::Info);
  usvfsSetCrashDumpType(nullptr, CrashDumpsType::Mini);
  usvfsSetCrashDumpPath(nullptr, "x");
  usvfsSetProcessDelay(nullptr, 5);
  EXPECT_EQ(nullptr, usvfsDupeParameters(nullptr));

  auto* p = usvfsCreateParameters();
  ASSERT_NE(nullptr, p);
  usvfsSetInstanceName(p, "params_test");
  usvfsSetDebugMode(p, FALSE);
  usvfsSetLogLevel(p, LogLevel::Warning);
  usvfsSetCrashDumpType(p, CrashDumpsType::Mini);
  usvfsSetCrashDumpPath(p, "C:\\dumps");
  usvfsSetProcessDelay(p, 10);

  auto* dupe = usvfsDupeParameters(p);
  ASSERT_NE(nullptr, dupe);
  auto* copy = usvfsCreateParameters();
  usvfsCopyParameters(p, copy);

  // a path that is empty, null or too long turns the dumps off
  usvfsSetCrashDumpPath(dupe, "");
  usvfsSetCrashDumpPath(copy, std::string(5000, 'a').c_str());
  usvfsSetCrashDumpType(copy, CrashDumpsType::Full);
  usvfsSetCrashDumpPath(copy, nullptr);

  usvfsFreeParameters(p);
  usvfsFreeParameters(dupe);
  usvfsFreeParameters(copy);
  usvfsFreeParameters(nullptr);

  // a connection that can't be made: a name no shared memory can have
  {
    auto* bad = usvfsCreateParameters();
    usvfsSetInstanceName(bad, "no\\such\\place\\for\\shared\\memory");
    EXPECT_FALSE(usvfsConnectVFS(bad));
    usvfsFreeParameters(bad);
  }

  // and with no vfs to be connected to, there are no processes
  size_t none = 7;
  EXPECT_TRUE(usvfsGetVFSProcessList(&none, nullptr));
  EXPECT_EQ(0u, none);
}

// crash dumps from a real (raised) exception, of every type, twice for the name that
// is taken, and into a folder that can't be created
TEST_F(UsvfsGlobalTest, ApiMiniDumpTest)
{
  const auto dir = (ActualFolder() / "dumps").native();
  std::filesystem::create_directories(ActualFolder());

  EXPECT_EQ(0, usvfsCreateMiniDump(nullptr, CrashDumpsType::None, dir.c_str()));

  auto dump = [](CrashDumpsType type, const wchar_t* path) {
    int res = -1;
    __try {
      RaiseException(0xE0001234, 0, 0, nullptr);
    } __except (res = usvfsCreateMiniDump(GetExceptionInformation(), type, path),
                EXCEPTION_EXECUTE_HANDLER) {
    }
    return res;
  };

  EXPECT_EQ(0, dump(CrashDumpsType::Mini, dir.c_str()));
  EXPECT_EQ(0, dump(CrashDumpsType::Mini, dir.c_str()));
  EXPECT_EQ(0, dump(CrashDumpsType::Data, dir.c_str()));
  EXPECT_EQ(0, dump(CrashDumpsType::Full, dir.c_str()));
  // a path that is a file, and one with characters no folder can have
  touch(ActualFolder() / "afile");
  EXPECT_NE(0, dump(CrashDumpsType::Mini, (ActualFolder() / "afile" / "x").c_str()));
  EXPECT_NE(0, dump(CrashDumpsType::Mini, L"?:*<>"));

  // every name that a dump of this process could take is used already
  {
    const auto crowded = ActualFolder() / "crowded";
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring base = std::filesystem::path(exe).filename().native();
    const std::wstring pid  = std::to_wstring(GetCurrentProcessId());
    touch(crowded / (base + L"-" + pid + L".dmp"));
    for (int i = 1; i <= 99; ++i) {
      wchar_t suffix[16];
      swprintf(suffix, 16, L"_%02d", i);
      touch(crowded / (base + L"-" + pid + suffix + L".dmp"));
    }
    EXPECT_EQ(4, dump(CrashDumpsType::Mini, crowded.c_str()));
  }
}

// A process that ended while some of its threads were writing to usvfs's shared log
// queue left the queue's lock taken for good, and the next usvfs call that logs
// here, starting the next hooked process, hung forever. Each run must end, and the
// next one must still start.
TEST_F(UsvfsGlobalTest, ExitWhileLoggingTest)
{
  // Mod Organizer's default; at debug level every hook call logs and the threads
  // never wait on each other long enough to write the error lines of this case
  {
    std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> p(
        usvfsCreateParameters(), &usvfsFreeParameters);
    usvfsSetLogLevel(p.get(), LogLevel::Warning);
    usvfsSetCrashDumpType(p.get(), CrashDumpsType::None);
    usvfsSetCrashDumpPath(p.get(), "");
    usvfsUpdateParameters(p.get());
  }

  // Mod Organizer always has a thread waiting for log messages; a sender that
  // wakes it holds the queue's lock longest, so read the same way here. The
  // thread stays blocked in the queue at the end and goes with the process.
  std::thread([] {
    std::string buffer(1024, '\0');
    for (;;) {
      usvfsGetLogMessages(buffer.data(), buffer.size(), true);
    }
  }).detach();

  // each run on a thread of its own, waited for through its handle: Wine's msvcp140
  // hangs a std::promise that is set while its future is in wait_for
  struct RunCall
  {
    const UsvfsGlobalTest* test;
    int result = -1;
    std::exception_ptr error;
  };
  for (int i = 0; i < 20; ++i) {
    auto* call     = new RunCall{this};
    HANDLE thread  = ::CreateThread(
        nullptr, 0,
        [](LPVOID p) -> DWORD {
          auto* c = static_cast<RunCall*>(p);
          try {
            c->result = c->test->Run();
          } catch (...) {
            c->error = std::current_exception();
          }
          return 0;
        },
        call, 0, nullptr);
    ASSERT_NE(nullptr, thread);
    const DWORD waited = ::WaitForSingleObject(thread, 30000);
    ::CloseHandle(thread);
    // a hang leaves the thread and its call behind; the test process ends anyway
    ASSERT_EQ(WAIT_OBJECT_0, waited)
        << "run " << i << " did not end, a usvfs lock was left taken";
    std::unique_ptr<RunCall> finished(call);
    if (finished->error) {
      std::rethrow_exception(finished->error);
    }
    ASSERT_EQ(0, finished->result) << "run " << i;
  }
}

int main(int argc, char* argv[])
{
  // load the USVFS DLL
  //
  const auto usvfs_dll =
      test::path_of_usvfs_lib(test::platform_dependant_executable("usvfs", "dll"));
  test::ScopedLoadLibrary loadDll(usvfs_dll.c_str());
  if (!loadDll) {
    std::wcerr << L"ERROR: failed to load usvfs dll: " << usvfs_dll.c_str() << L", "
               << GetLastError() << L"\n";
    return 3;
  }

  testing::InitGoogleTest(&argc, argv);

  UsvfsGlobalTest::ForceUsvfsLogs();

  usvfsInitLogging(false);

  return RUN_ALL_TESTS();
}

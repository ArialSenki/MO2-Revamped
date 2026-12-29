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

// this file depends on so many stuff that the easiest way is to include
// pch.h from shared
#include "pch.h"

#include <test_helpers.h>

#include <filesystem>
#include <fstream>
#include <thread>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include <inject.h>
#include <stringutils.h>
#include <windows_sane.h>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>

#include <hookcontext.h>
#include <hooks/dirlisting.h>
#include <hooks/kernel32.h>
#include <hooks/ntdll.h>
#include <logging.h>
#include <maptracker.h>
#include <shared_memory.h>
#include <sharedparameters.h>
#include <stringcast.h>
#include <unicodestring.h>
#include <usvfs.h>

#include <gmock/gmock-matchers.h>
#include <gtest/gtest.h>

#include <sddl.h>

namespace spd = spdlog;

namespace ush = usvfs::shared;

// name of a file to be created in the virtual fs. Shouldn't exist on disc but the
// directory must exist
static LPCSTR VIRTUAL_FILEA  = "C:/np.exe";
static LPCWSTR VIRTUAL_FILEW = L"C:/np.exe";

// a real file on disc that has to exist
static LPCSTR REAL_FILEA  = "C:/windows/notepad.exe";
static LPCWSTR REAL_FILEW = L"C:/windows/notepad.exe";

static LPCSTR REAL_DIRA  = "C:/windows/Logs";
static LPCWSTR REAL_DIRW = L"C:/windows/Logs";

static std::shared_ptr<spdlog::logger> logger()
{
  std::shared_ptr<spdlog::logger> result = spdlog::get("test");
  if (result.get() == nullptr) {
    result = spdlog::stdout_logger_mt("test");
  }
  return result;
}

auto defaultUsvfsParams(const char* instanceName = "usvfs_test")
{
  std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> parameters{
      usvfsCreateParameters(), &usvfsFreeParameters};

  usvfsSetInstanceName(parameters.get(), instanceName);
  usvfsSetDebugMode(parameters.get(), true);
  usvfsSetLogLevel(parameters.get(), LogLevel::Debug);
  usvfsSetCrashDumpType(parameters.get(), CrashDumpsType::None);
  usvfsSetCrashDumpPath(parameters.get(), "");

  return std::move(parameters);
}

class USVFSTest : public testing::Test
{
public:
  void SetUp()
  {
    SHMLogger::create("usvfs");
    // need to initialize logging in the context of the dll
    usvfsInitLogging();
  }

  void TearDown()
  {
    std::array<char, 1024> buffer;
    while (SHMLogger::instance().tryGet(buffer.data(), buffer.size())) {
      std::cout << buffer.data() << std::endl;
    }
    SHMLogger::free();
  }

private:
};

class USVFSTestWithReroute : public testing::Test
{
public:
  void SetUp()
  {
    SHMLogger::create("usvfs");
    // need to initialize logging in the context of the dll
    usvfsInitLogging();

    auto params = defaultUsvfsParams();
    m_Context.reset(usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
    usvfs::RedirectionTreeContainer& tree = m_Context->redirectionTable();
    tree.addFile(
        ush::string_cast<std::string>(VIRTUAL_FILEW, ush::CodePage::UTF8).c_str(),
        usvfs::RedirectionDataLocal(REAL_FILEA));
  }

  void TearDown()
  {
    std::array<char, 1024> buffer;
    while (SHMLogger::instance().tryGet(buffer.data(), buffer.size())) {
      std::cout << buffer.data() << std::endl;
    }
    m_Context.reset();
    SHMLogger::free();
  }

private:
  std::unique_ptr<usvfs::HookContext> m_Context;
};

class USVFSTestAuto : public testing::Test
{
public:
  void SetUp()
  {
    // the DLL's logger first: without it these tests crashed when run on their own
    // (--gtest_filter), as only the other fixtures set it up
    SHMLogger::create("usvfs");
    usvfsInitLogging();
    auto params = defaultUsvfsParams();
    usvfsConnectVFS(params.get());
  }

  void TearDown()
  {
    usvfsDisconnectVFS();

    std::array<char, 1024> buffer;
    while (SHMLogger::instance().tryGet(buffer.data(), buffer.size())) {
      std::cout << buffer.data() << std::endl;
    }
    SHMLogger::free();
  }

private:
};

TEST_F(USVFSTest, CanResizeRedirectiontree)
{
  using usvfs::shared::MissingThrow;
  ASSERT_NO_THROW({
    usvfs::RedirectionTreeContainer container("treetest_shm", 1024);
    for (char i = 'a'; i <= 'z'; ++i) {
      for (char j = 'a'; j <= 'z'; ++j) {
        std::string name = std::string(R"(C:\temp\)") + i + j;
        container.addFile(name, usvfs::RedirectionDataLocal("gaga"), false);
      }
    }

    ASSERT_EQ("gaga", container->node("C:")
                          ->node("temp")
                          ->node("aa", MissingThrow)
                          ->data()
                          .linkTarget);
    ASSERT_EQ("gaga", container->node("C:")
                          ->node("temp")
                          ->node("az", MissingThrow)
                          ->data()
                          .linkTarget);
  });
}

/*
TEST_F(USVFSTest, CreateFileHookReportsCorrectErrorOnMissingFile)
{
  ASSERT_NO_THROW({
    USVFSParameters params;
    USVFSInitParameters(&params, "usvfs_test", true, LogLevel::Debug,
CrashDumpsType::None, ""); std::unique_ptr<usvfs::HookContext>
ctx(CreateHookContext(params, ::GetModuleHandle(nullptr))); HANDLE res =
usvfs::hook_CreateFileW(VIRTUAL_FILEW , GENERIC_READ , FILE_SHARE_READ |
FILE_SHARE_WRITE , nullptr , OPEN_EXISTING , FILE_ATTRIBUTE_NORMAL , nullptr);

    ASSERT_EQ(INVALID_HANDLE_VALUE, res);
    ASSERT_EQ(ERROR_FILE_NOT_FOUND, ::GetLastError());
  });
}
*/

/*
TEST_F(USVFSTestWithReroute, CreateFileHookRedirectsFile)
{
  ASSERT_NE(INVALID_HANDLE_VALUE
            , usvfs::hook_CreateFileW(VIRTUAL_FILEW
                                  , GENERIC_READ
                                  , FILE_SHARE_READ | FILE_SHARE_WRITE
                                  , nullptr
                                  , OPEN_EXISTING
                                  , FILE_ATTRIBUTE_NORMAL
                                  , nullptr));
}
*/

TEST_F(USVFSTest, GetFileAttributesHookReportsCorrectErrorOnMissingFile)
{
  ASSERT_NO_THROW({
    try {
      auto params = defaultUsvfsParams();
      std::unique_ptr<usvfs::HookContext> ctx(
          usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
      DWORD res = usvfs::hook_GetFileAttributesW(VIRTUAL_FILEW);

      ASSERT_EQ(INVALID_FILE_ATTRIBUTES, res);
      ASSERT_EQ(ERROR_FILE_NOT_FOUND, ::GetLastError());
    } catch (const std::exception& e) {
      logger()->error("Exception: {}", e.what());
      throw;
    }
  });
}

TEST_F(USVFSTest, GetFileAttributesHookRedirectsFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> ctx(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  usvfs::RedirectionTreeContainer& tree = ctx->redirectionTable();

  tree.addFile(
      ush::string_cast<std::string>(VIRTUAL_FILEW, ush::CodePage::UTF8).c_str(),
      usvfs::RedirectionDataLocal(REAL_FILEA));

  ASSERT_EQ(::GetFileAttributesW(REAL_FILEW),
            usvfs::hook_GetFileAttributesW(VIRTUAL_FILEW));
}
/*
TEST_F(USVFSTest, GetFullPathNameOnRegularCurrentDirectory)
{
  USVFSParameters params;
  USVFSInitParameters(&params, "usvfs_test", true, LogLevel::Debug,
CrashDumpsType::None, ""); std::unique_ptr<usvfs::HookContext>
ctx(CreateHookContext(params, ::GetModuleHandle(nullptr)));

  std::wstring expected = winapi::wide::getCurrentDirectory() + L"\\filename.txt";

  DWORD bufferLength = 32767;
  std::unique_ptr<wchar_t[]> buffer(new wchar_t[bufferLength]);
  LPWSTR filePart = nullptr;

  DWORD res = usvfs::hook_GetFullPathNameW(L"filename.txt", bufferLength, buffer.get(),
&filePart);

  ASSERT_NE(0UL, res);
  ASSERT_EQ(expected, std::wstring(buffer.get()));
}*/

// small wrapper to call usvfs::hook_NtOpenFile with a path
//
// at some point in time, changes were made to USVFS such that calling a hooked
// function from a handle obtained from a non-hooked function would not work anymore,
// meaning that function such as CreateFileW that have no hook equivalent cannot
// be used to test hook functions
//
// this function is useful to simulate a CreateFileW by internally using the hook
// version of NtOpenFile
//
HANDLE hooked_NtOpenFile(LPCWSTR path, ACCESS_MASK accessMask, ULONG shareAccess,
                         ULONG openOptions)
{
  constexpr size_t BUFFER_SIZE = 2048;
  IO_STATUS_BLOCK statusBlock;
  OBJECT_ATTRIBUTES attributes;
  attributes.SecurityDescriptor       = 0;
  attributes.SecurityQualityOfService = 0;
  attributes.RootDirectory            = 0;
  attributes.Attributes               = 0;
  attributes.Length                   = sizeof(OBJECT_ATTRIBUTES);

  WCHAR stringBuffer[BUFFER_SIZE];
  UNICODE_STRING string;
  string.Buffer = stringBuffer;
  lstrcpyW(stringBuffer, L"\\??\\");
  lstrcatW(stringBuffer, path);
  string.Length         = static_cast<USHORT>(lstrlenW(stringBuffer) * 2);
  string.MaximumLength  = BUFFER_SIZE;
  attributes.ObjectName = &string;

  HANDLE ret = INVALID_HANDLE_VALUE;
  if (usvfs::hook_NtOpenFile(&ret, accessMask, &attributes, &statusBlock, shareAccess,
                             openOptions) != STATUS_SUCCESS) {
    return INVALID_HANDLE_VALUE;
  }

  return ret;
}

TEST_F(USVFSTest, NtQueryDirectoryFileRegularFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> ctx(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));

  HANDLE hdl =
      hooked_NtOpenFile(L"C:\\", FILE_GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  ASSERT_NE(INVALID_HANDLE_VALUE, hdl);

  IO_STATUS_BLOCK status;
  char buffer[1024];

  usvfs::hook_NtQueryDirectoryFile(hdl, nullptr, nullptr, nullptr, &status, buffer,
                                   1024, FileDirectoryInformation, TRUE, nullptr, TRUE);

  ASSERT_EQ(STATUS_SUCCESS, status.Status);

  usvfs::hook_NtClose(hdl);
}

TEST_F(USVFSTest, NtQueryDirectoryFileFindsVirtualFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> ctx(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  usvfs::RedirectionTreeContainer& tree = ctx->redirectionTable();

  tree.addFile(L"C:\\np.exe", usvfs::RedirectionDataLocal(REAL_FILEA));

  HANDLE hdl =
      hooked_NtOpenFile(L"C:\\", FILE_GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  ASSERT_NE(INVALID_HANDLE_VALUE, hdl);

  IO_STATUS_BLOCK status;
  char buffer[1024];

  usvfs::UnicodeString fileName(L"np.exe");

  usvfs::hook_NtQueryDirectoryFile(hdl, nullptr, nullptr, nullptr, &status, buffer,
                                   1024, FileDirectoryInformation, TRUE,
                                   static_cast<PUNICODE_STRING>(fileName), TRUE);

  FILE_DIRECTORY_INFORMATION* info =
      reinterpret_cast<FILE_DIRECTORY_INFORMATION*>(buffer);
  ASSERT_EQ(STATUS_SUCCESS, status.Status);
  ASSERT_EQ(std::wstring_view(L"np.exe"),
            std::wstring_view(info->FileName, info->FileNameLength / sizeof(WCHAR)));

  usvfs::hook_NtClose(hdl);
}

TEST_F(USVFSTest, NtQueryDirectoryFileExVirtualFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> ctx(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  usvfs::RedirectionTreeContainer& tree = ctx->redirectionTable();

  tree.addFile(L"C:\\0123456789.txt", usvfs::RedirectionDataLocal(REAL_FILEA));
  tree.addFile(L"C:\\123456", usvfs::RedirectionDataLocal(REAL_FILEA));
  tree.addFile(L"C:\\abcdef", usvfs::RedirectionDataLocal(REAL_FILEA));
  tree.addFile(L"C:\\abcdefghijklmnopqrstuvwxyz.txt",
               usvfs::RedirectionDataLocal(REAL_FILEA));

  HANDLE hdl =
      hooked_NtOpenFile(L"C:\\", FILE_GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  ASSERT_NE(INVALID_HANDLE_VALUE, hdl);

  IO_STATUS_BLOCK status;

  constexpr size_t BUFFER_SIZE = 2048;
  char buffer[BUFFER_SIZE];

  std::vector<std::wstring> foundFiles;
  while (usvfs::hook_NtQueryDirectoryFileEx(
             hdl, nullptr, nullptr, nullptr, &status, buffer, BUFFER_SIZE,
             FileFullDirectoryInformation, 0, nullptr) == STATUS_SUCCESS) {
    std::size_t offset = 0;
    while (offset < BUFFER_SIZE) {
      const auto* info = reinterpret_cast<FILE_FULL_DIR_INFORMATION*>(buffer + offset);
      foundFiles.emplace_back(info->FileName, info->FileNameLength / sizeof(wchar_t));

      if (info->NextEntryOffset == 0) {
        break;  // no more entries
      }

      offset += info->NextEntryOffset;
    }
  }

  ASSERT_THAT(foundFiles,
              ::testing::IsSupersetOf({L"0123456789.txt", L"123456", L"abcdef",
                                       L"abcdefghijklmnopqrstuvwxyz.txt"}));

  usvfs::hook_NtClose(hdl);
}

// the tests also run under Wine, which does not implement every query and names
// files with the case they have on disk
static bool underWine()
{
  return ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "wine_get_version") !=
         nullptr;
}

static void expectSameName(const std::wstring& expected, const std::wstring& actual)
{
  const auto lower = [](std::wstring name) {
    ::CharLowerBuffW(name.data(), static_cast<DWORD>(name.size()));
    return name;
  };
  EXPECT_EQ(lower(expected), lower(actual));
}

TEST_F(USVFSTest, NtQueryObjectVirtualFile)
{
  std::wstring c_drive_device;
  {
    // find the device path for C:
    HANDLE hdl = ::CreateFileW(
        L"C:\\", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, hdl);

    char buffer[2048];
    ASSERT_EQ(STATUS_SUCCESS, ::NtQueryObject(hdl, ObjectNameInformation, buffer,
                                              sizeof(buffer), nullptr));

    OBJECT_NAME_INFORMATION* information =
        reinterpret_cast<OBJECT_NAME_INFORMATION*>(buffer);

    c_drive_device =
        std::wstring(information->Name.Buffer, information->Name.Length / 2);

    ::CloseHandle(hdl);
  }

  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> ctx(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  usvfs::RedirectionTreeContainer& tree = ctx->redirectionTable();

  tree.addFile(L"C:\\np.exe", usvfs::RedirectionDataLocal(REAL_FILEA));

  HANDLE hdl = hooked_NtOpenFile(L"C:\\np.exe", FILE_GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 FILE_NON_DIRECTORY_FILE | FILE_OPEN_FOR_BACKUP_INTENT);
  ASSERT_NE(INVALID_HANDLE_VALUE, hdl) << "last error=" << ::GetLastError();

  {
    char buffer[1024];
    IO_STATUS_BLOCK status;
    const auto res = usvfs::hook_NtQueryInformationFile(
        hdl, &status, buffer, sizeof(buffer), FileNameInformation);
    ASSERT_EQ(STATUS_SUCCESS, res);
    ASSERT_EQ(STATUS_SUCCESS, status.Status);

    FILE_NAME_INFORMATION* fileNameInfo =
        reinterpret_cast<FILE_NAME_INFORMATION*>(buffer);
    ASSERT_EQ(L"\\np.exe",
              std::wstring(fileNameInfo->FileName, fileNameInfo->FileNameLength / 2));
  }

  // Wine 10 answers FileNormalizedNameInformation with STATUS_NOT_IMPLEMENTED, and
  // its own error for a buffer too small for the name
  if (!underWine()) {
    char buffer[1024];
    IO_STATUS_BLOCK status;
    const auto res = usvfs::hook_NtQueryInformationFile(
        hdl, &status, buffer, sizeof(buffer), FileNormalizedNameInformation);
    ASSERT_EQ(STATUS_SUCCESS, res);
    ASSERT_EQ(STATUS_SUCCESS, status.Status);
    ASSERT_EQ(sizeof(ULONG) + 7 * 2, status.Information);

    FILE_NAME_INFORMATION* fileNameInfo =
        reinterpret_cast<FILE_NAME_INFORMATION*>(buffer);
    ASSERT_EQ(L"\\np.exe",
              std::wstring(fileNameInfo->FileName, fileNameInfo->FileNameLength / 2));
  }

  // buffer of size should be too small for the original path (\Windows\notepad.exe)
  // but not for \np.exe
  if (!underWine()) {
    // the required size should be sizeof(ULONG) + 7 * 2 but apparently that is
    // not enough for the CI so using 16 * 2 which should be large enough for
    // the hooked version, but still too short for the non-hooked one
    char buffer[sizeof(ULONG) + 7 * 2];
    IO_STATUS_BLOCK status;
    NTSTATUS res;

    res = ::NtQueryInformationFile(hdl, &status, buffer, sizeof(buffer),
                                   FileNameInformation);
    ASSERT_EQ(STATUS_BUFFER_OVERFLOW, res);
    ASSERT_EQ(STATUS_BUFFER_OVERFLOW, status.Status);

    res = usvfs::hook_NtQueryInformationFile(hdl, &status, buffer, sizeof(buffer),
                                             FileNameInformation);
    ASSERT_EQ(STATUS_SUCCESS, res);
    ASSERT_EQ(STATUS_SUCCESS, status.Status);
    ASSERT_EQ(sizeof(ULONG) + 7 * 2, status.Information);

    FILE_NAME_INFORMATION* fileNameInfo =
        reinterpret_cast<FILE_NAME_INFORMATION*>(buffer);
    ASSERT_EQ(L"\\np.exe",
              std::wstring(fileNameInfo->FileName, fileNameInfo->FileNameLength / 2));
  }

  {
    char buffer[2048];
    const auto res = usvfs::hook_NtQueryObject(hdl, ObjectNameInformation, buffer,
                                               sizeof(buffer), nullptr);
    ASSERT_EQ(STATUS_SUCCESS, res);

    OBJECT_NAME_INFORMATION* information =
        reinterpret_cast<OBJECT_NAME_INFORMATION*>(buffer);
    expectSameName(c_drive_device + L"np.exe",
                   std::wstring(information->Name.Buffer,
                                information->Name.Length / sizeof(wchar_t)));
  }

  {
    // expected length is sizeof struct + size of path (in bytes), including the
    // null-character
    const auto expectedLength =
        sizeof(OBJECT_NAME_INFORMATION) + c_drive_device.size() * 2 + 12 + 2;
    ULONG requiredLength;
    NTSTATUS res;
    char buffer[2048];

    res =
        usvfs::hook_NtQueryObject(hdl, ObjectNameInformation, buffer,
                                  sizeof(OBJECT_NAME_INFORMATION) - 1, &requiredLength);
    ASSERT_EQ(STATUS_INFO_LENGTH_MISMATCH, res);
    ASSERT_EQ(expectedLength, requiredLength);

    res = usvfs::hook_NtQueryObject(hdl, ObjectNameInformation, buffer,
                                    sizeof(OBJECT_NAME_INFORMATION), &requiredLength);
    ASSERT_EQ(STATUS_BUFFER_OVERFLOW, res);
    ASSERT_EQ(expectedLength, requiredLength);
  }

  usvfs::hook_NtClose(hdl);
}

TEST_F(USVFSTestAuto, CannotCreateLinkToFileInNonexistantDirectory)
{
  ASSERT_EQ(FALSE, usvfsVirtualLinkFile(
                       REAL_FILEW, L"c:/this_directory_shouldnt_exist/np.exe", FALSE));
}

TEST_F(USVFSTestAuto, CanCreateMultipleLinks)
{
  static LPCWSTR outFile            = LR"(C:\np.exe)";
  static LPCWSTR outDir             = LR"(C:\logs)";
  static LPCWSTR outDirCanonizeTest = LR"(C:\.\not/../logs\.\a\.\b\.\c\..\.\..\.\..\)";
  ASSERT_EQ(TRUE, usvfsVirtualLinkFile(REAL_FILEW, outFile, 0));
  ASSERT_EQ(TRUE, usvfsVirtualLinkDirectoryStatic(REAL_DIRW, outDir, 0));

  // both file and dir exist and have the correct type
  ASSERT_NE(INVALID_FILE_ATTRIBUTES, usvfs::hook_GetFileAttributesW(outFile));
  ASSERT_NE(INVALID_FILE_ATTRIBUTES, usvfs::hook_GetFileAttributesW(outDir));
  ASSERT_EQ(0UL, usvfs::hook_GetFileAttributesW(outFile) & FILE_ATTRIBUTE_DIRECTORY);
  ASSERT_NE(0UL, usvfs::hook_GetFileAttributesW(outDir) & FILE_ATTRIBUTE_DIRECTORY);
  ASSERT_NE(0UL, usvfs::hook_GetFileAttributesW(outDirCanonizeTest) &
                     FILE_ATTRIBUTE_DIRECTORY);
}

// a file linked with LINKFLAG_FAILIFEXISTS keeps the link it has: the flag used to be
// passed to the tree as node flags, which also made every linked file a directory node
TEST_F(USVFSTestAuto, FailIfExistsKeepsTheFirstLink)
{
  static LPCWSTR outFile = LR"(C:\usvfs_failifexists_test.exe)";
  WIN32_FILE_ATTRIBUTE_DATA real{};
  ASSERT_TRUE(::GetFileAttributesExW(REAL_FILEW, GetFileExInfoStandard, &real));
  WIN32_FILE_ATTRIBUTE_DATA other{};
  ASSERT_TRUE(
      ::GetFileAttributesExW(LR"(C:\Windows\win.ini)", GetFileExInfoStandard, &other));
  ASSERT_NE(real.nFileSizeLow, other.nFileSizeLow);

  ASSERT_EQ(TRUE, usvfsVirtualLinkFile(REAL_FILEW, outFile, 0));
  usvfsVirtualLinkFile(LR"(C:\Windows\win.ini)", outFile, LINKFLAG_FAILIFEXISTS);

  WIN32_FILE_ATTRIBUTE_DATA linked{};
  ASSERT_TRUE(usvfs::hook_GetFileAttributesExW(outFile, GetFileExInfoStandard, &linked));
  EXPECT_EQ(real.nFileSizeLow, linked.nFileSizeLow);
  EXPECT_EQ(0UL, linked.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

// a recursive link of mods with many nested folders (listed by several threads, then
// added to the tree in order) maps every file of every folder, later links win,
// skipped folders and suffixes stay out, and LINKFLAG_FAILIFSKIPPED stops the folder
// with the skipped name at that name, as the old one-folder-per-call recursion did
TEST_F(USVFSTestAuto, RecursiveLinkOfNestedFolders)
{
  namespace sfs = std::filesystem;
  wchar_t temp[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  const sfs::path root = sfs::path(temp) / L"usvfs_recursive_link_test";
  sfs::remove_all(root);
  const sfs::path data = root / L"data";
  sfs::create_directories(data);

  const auto write = [](const sfs::path& p, size_t size) {
    sfs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << std::string(size, 'x');
  };

  const sfs::path modA = root / L"modA";
  const sfs::path modB = root / L"modB";
  std::vector<std::pair<sfs::path, size_t>> expected;  // relative to data
  for (int i = 0; i < 12; ++i) {
    const sfs::path dir = sfs::path(L"d" + std::to_wstring(i));
    for (int j = 0; j < 3; ++j) {
      const sfs::path file = dir / (L"sub" + std::to_wstring(j)) / L"deep" /
                             (L"f" + std::to_wstring(j) + L".nif");
      write(modA / file, 10 + i + j);
      expected.push_back({file, 10 + i + j});
    }
    write(modA / dir / L"top.dds", 50 + i);
    expected.push_back({dir / L"top.dds", i % 2 == 0 ? size_t(90) : size_t(50 + i)});
    if (i % 2 == 0) {
      write(modB / dir / L"TOP.dds", 90);  // later link wins, other case
    }
    write(modA / dir / L"skipme" / L"hidden.esp", 1);
    write(modA / dir / L"junk.tmp", 1);
  }
  write(modA / L"plugin.esp", 7);
  expected.push_back({L"plugin.esp", 7});

  usvfsAddSkipDirectory(L"skipme");
  usvfsAddSkipFileSuffix(L".tmp");
  usvfsReserveVirtualMappings(1000);

  ASSERT_EQ(TRUE, usvfsVirtualLinkDirectoryStatic(modA.c_str(), data.c_str(),
                                                  LINKFLAG_RECURSIVE));
  ASSERT_EQ(TRUE, usvfsVirtualLinkDirectoryStatic(modB.c_str(), data.c_str(),
                                                  LINKFLAG_RECURSIVE));

  for (const auto& [file, size] : expected) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    ASSERT_TRUE(usvfs::hook_GetFileAttributesExW((data / file).c_str(),
                                                 GetFileExInfoStandard, &info))
        << file.string();
    EXPECT_EQ(size, info.nFileSizeLow) << file.string();
  }
  for (int i = 0; i < 12; ++i) {
    const sfs::path dir = data / (L"d" + std::to_wstring(i));
    EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
              usvfs::hook_GetFileAttributesW((dir / L"skipme" / L"hidden.esp").c_str()));
    EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
              usvfs::hook_GetFileAttributesW((dir / L"junk.tmp").c_str()));
  }

  // a skipped name with LINKFLAG_FAILIFSKIPPED: in a subfolder it stops that folder
  // (names listed after it are left out) and the link goes on; at the top it fails
  const sfs::path modC = root / L"modC";
  write(modC / L"s" / L"a.txt", 3);
  write(modC / L"s" / L"skipme" / L"x.txt", 3);
  write(modC / L"s" / L"z.txt", 3);
  write(modC / L"t" / L"b.txt", 4);
  EXPECT_EQ(TRUE, usvfsVirtualLinkDirectoryStatic(
                      modC.c_str(), data.c_str(),
                      LINKFLAG_RECURSIVE | LINKFLAG_FAILIFSKIPPED));
  EXPECT_NE(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((data / L"s" / L"a.txt").c_str()));
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((data / L"s" / L"z.txt").c_str()));
  EXPECT_NE(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((data / L"t" / L"b.txt").c_str()));
  EXPECT_EQ(FALSE, usvfsVirtualLinkDirectoryStatic(
                       (modC / L"s").c_str(), data.c_str(),
                       LINKFLAG_RECURSIVE | LINKFLAG_FAILIFSKIPPED));

  usvfsClearSkipDirectories();
  usvfsClearSkipFileSuffixes();
  usvfsClearVirtualMappings();
  std::error_code ec;
  sfs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------------
// batch links (usvfsVirtualLinkDirectoriesStatic)

namespace
{
namespace sfs = std::filesystem;

struct TestLink
{
  std::wstring source;
  std::wstring destination;
  unsigned int flags;
};

// every node below `node` as "path|flags|target", in the tree's order, so two trees
// compare equal only with the same names (in the same case), flags and targets
void walkTree(const usvfs::RedirectionTree& node, const std::string& path,
              std::vector<std::string>& out)
{
  unsigned int flags = 0;
  for (unsigned int bit = 0; bit < 8; ++bit) {
    if (node.hasFlag(static_cast<usvfs::shared::TreeFlags>(1u << bit))) {
      flags |= 1u << bit;
    }
  }
  out.push_back(path + "|" + std::to_string(flags) + "|" +
                node.data().linkTarget.c_str());
  for (auto it = node.filesBegin(); it != node.filesEnd(); ++it) {
    walkTree(*it->second, path + "\\" + it->second->name(), out);
  }
}

std::vector<std::string> treeLines(const std::string& shmName)
{
  // attaches to the tree the dll holds, and detaches again
  usvfs::RedirectionTreeContainer tree(shmName);
  std::vector<std::string> lines;
  walkTree(*tree.get(), "", lines);
  return lines;
}

struct LinkOutcome
{
  std::vector<BOOL> results;
  std::vector<std::string> tree;
  std::vector<std::string> inverse;
};

LinkOutcome outcome(std::vector<BOOL> results)
{
  char name[260]{};
  usvfsGetCurrentVFSName(name, sizeof(name));
  // the inverse tree only gets a few names here and never grows past its first block
  return {std::move(results), treeLines(name), treeLines("inv_usvfs_test_1")};
}

LinkOutcome linkOneByOne(const std::vector<TestLink>& links, size_t count)
{
  usvfsClearVirtualMappings();
  std::vector<BOOL> results;
  for (size_t i = 0; i < count; ++i) {
    results.push_back(usvfsVirtualLinkDirectoryStatic(
        links[i].source.c_str(), links[i].destination.c_str(), links[i].flags));
  }
  return outcome(std::move(results));
}

struct ProgressLog
{
  std::vector<size_t> calls;
  size_t stopAt = 0;  // 0: never
};

BOOL WINAPI recordProgress(size_t linked, void* userData)
{
  auto* log = static_cast<ProgressLog*>(userData);
  log->calls.push_back(linked);
  return (log->stopAt != 0 && linked == log->stopAt) ? FALSE : TRUE;
}

std::vector<usvfsDirectoryLink> batchOf(const std::vector<TestLink>& links)
{
  std::vector<usvfsDirectoryLink> batch;
  for (const auto& l : links) {
    batch.push_back({l.source.c_str(), l.destination.c_str(), l.flags});
  }
  return batch;
}

void writeTestFile(const sfs::path& p, const std::string& content)
{
  sfs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << content;
}

// 150 mods (past the 64 links listed ahead) of a few files in shared folders, names
// overriding the mod below in another case, folders spelled in another case, skipped
// folders and suffixes, executables for the inverse tree, empty folders; and links with
// every flag: FAILIFEXISTS failing and not, non-recursive, FAILIFSKIPPED failing, two
// create targets, a missing source, a destination whose parent doesn't exist
std::vector<TestLink> makeBatchTestMods(const sfs::path& root)
{
  sfs::remove_all(root);
  const sfs::path data = root / L"data";
  writeTestFile(data / L"real.txt", "real");
  writeTestFile(data / L"Meshes" / L"vanilla.nif", "vanilla");
  writeTestFile(root / L"overwrite" / L"SKSE" / L"overwritten.ini", "ini");

  static const wchar_t* dirs[] = {L"meshes\\a", L"Meshes\\B", L"textures",
                                  L"scripts\\source", L"sound\\fx\\deep"};
  const auto name = [](int mod, int file) {
    return L"m" + std::to_wstring(mod) + L"_f" + std::to_wstring(file) + L".nif";
  };

  std::vector<TestLink> links;
  for (int m = 0; m < 150; ++m) {
    wchar_t modName[16];
    swprintf_s(modName, L"mod%03d", m);
    const sfs::path mod = root / L"mods" / modName;

    for (int f = 0; f < 2 + (m % 7); ++f) {
      std::wstring file = name(m, f);
      if (f % 3 == 0 && m > 0) {
        // the same name as the mod below, in upper case every other time
        file = name(m - 1, f);
        if (f % 2 == 0) {
          for (auto& c : file) {
            c = static_cast<wchar_t>(towupper(c));
          }
        }
      }
      writeTestFile(mod / dirs[(m + f) % 5] / file, "mod" + std::to_string(m));
    }
    if (m % 5 == 0) {
      writeTestFile(mod / L"skipme" / L"hidden.esp", "x");
    }
    if (m % 4 == 0) {
      writeTestFile(mod / L"textures" / L"junk.tmp", "x");
    }
    if (m % 6 == 0) {
      writeTestFile(mod / L"SKSE" / L"Plugins" / (L"p" + std::to_wstring(m) + L".dll"),
                    "dll");
    }
    if (m % 9 == 0) {
      writeTestFile(mod / L"tool.exe", "exe");
    }
    if (m % 8 == 3) {
      sfs::create_directories(mod / L"empty" / L"Empty2");
    }

    unsigned int flags = LINKFLAG_RECURSIVE;
    std::wstring destination = data.wstring();
    if (m == 5 || m == 60) {
      flags |= LINKFLAG_FAILIFEXISTS;  // data exists: fails
    } else if (m == 7 || m == 8) {
      flags |= LINKFLAG_FAILIFEXISTS;  // not on disk: both succeed, 8 wins
      destination = (data / L"virtualonly").wstring();
    } else if (m == 11 || m == 99) {
      flags       = 0;  // not recursive
      destination = (data / L"flat").wstring();
    } else if (m == 15 || m == 70) {
      flags |= LINKFLAG_FAILIFSKIPPED;  // has skipme: fails
    } else if (m == 17) {
      flags |= LINKFLAG_CREATETARGET;
    }
    links.push_back({mod.wstring(), destination, flags});
  }

  links.push_back(
      {(root / L"mods" / L"missing").wstring(), data.wstring(), LINKFLAG_RECURSIVE});
  links.push_back({(root / L"mods" / L"mod003").wstring(),
                   (root / L"nowhere" / L"deeper" / L"data").wstring(),
                   LINKFLAG_RECURSIVE});
  links.push_back({(root / L"overwrite").wstring(), data.wstring(),
                   LINKFLAG_RECURSIVE | LINKFLAG_CREATETARGET});
  return links;
}

}  // namespace

// the batch link makes the same tree, inverse tree and results as the same links made
// one by one, reports progress after each link, and a stop leaves the tree of the links
// made so far
TEST_F(USVFSTestAuto, BatchLinkMatchesSequentialLinks)
{
  wchar_t temp[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  const sfs::path root = sfs::path(temp) / L"usvfs_batch_link_test";
  const auto links     = makeBatchTestMods(root);
  const auto batch     = batchOf(links);

  usvfsAddSkipDirectory(L"skipme");
  usvfsAddSkipFileSuffix(L".tmp");

  const LinkOutcome sequential = linkOneByOne(links, links.size());

  // the setup gives what the test is about
  EXPECT_EQ(FALSE, sequential.results[5]);
  EXPECT_EQ(TRUE, sequential.results[7]);
  EXPECT_EQ(TRUE, sequential.results[8]);
  EXPECT_EQ(FALSE, sequential.results[15]);
  EXPECT_EQ(FALSE, sequential.results[links.size() - 2]);
  EXPECT_GT(sequential.tree.size(), 400u);
  EXPECT_GT(sequential.inverse.size(), 30u);

  usvfsClearVirtualMappings();
  std::vector<BOOL> results(links.size(), 2);
  ProgressLog progress;
  ASSERT_EQ(TRUE, usvfsVirtualLinkDirectoriesStatic(batch.data(), batch.size(),
                                                    results.data(), &recordProgress,
                                                    &progress));
  const LinkOutcome batched = outcome(results);

  EXPECT_EQ(sequential.results, batched.results);
  EXPECT_EQ(sequential.tree, batched.tree);
  EXPECT_EQ(sequential.inverse, batched.inverse);
  ASSERT_EQ(links.size(), progress.calls.size());
  for (size_t i = 0; i < progress.calls.size(); ++i) {
    EXPECT_EQ(i + 1, progress.calls[i]);
  }

  // stopped after 40 links: the tree of the first 40, no further results
  const LinkOutcome first40 = linkOneByOne(links, 40);
  usvfsClearVirtualMappings();
  std::fill(results.begin(), results.end(), 2);
  ProgressLog stopping;
  stopping.stopAt = 40;
  EXPECT_EQ(FALSE, usvfsVirtualLinkDirectoriesStatic(batch.data(), batch.size(),
                                                     results.data(), &recordProgress,
                                                     &stopping));
  EXPECT_EQ(static_cast<DWORD>(ERROR_CANCELLED), GetLastError());
  EXPECT_EQ(40u, stopping.calls.size());
  const LinkOutcome stopped = outcome({results.begin(), results.begin() + 40});
  EXPECT_EQ(first40.results, stopped.results);
  EXPECT_EQ(first40.tree, stopped.tree);
  EXPECT_EQ(first40.inverse, stopped.inverse);
  for (size_t i = 40; i < results.size(); ++i) {
    EXPECT_EQ(FALSE, results[i]) << i;
  }

  // no progress callback and no results, a batch of one, an empty batch
  usvfsClearVirtualMappings();
  EXPECT_EQ(TRUE, usvfsVirtualLinkDirectoriesStatic(batch.data(), batch.size(), nullptr,
                                                    nullptr, nullptr));
  EXPECT_EQ(sequential.tree, outcome({}).tree);

  const LinkOutcome one = linkOneByOne(links, 1);
  usvfsClearVirtualMappings();
  BOOL oneResult = FALSE;
  EXPECT_EQ(TRUE, usvfsVirtualLinkDirectoriesStatic(batch.data(), 1, &oneResult,
                                                    nullptr, nullptr));
  EXPECT_EQ(one.results[0], oneResult);
  EXPECT_EQ(one.tree, outcome({}).tree);

  EXPECT_EQ(TRUE, usvfsVirtualLinkDirectoriesStatic(nullptr, 0, nullptr, nullptr,
                                                    nullptr));
  EXPECT_EQ(FALSE, usvfsVirtualLinkDirectoriesStatic(nullptr, 3, nullptr, nullptr,
                                                     nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_INVALID_PARAMETER), GetLastError());

  usvfsClearSkipDirectories();
  usvfsClearSkipFileSuffixes();
  usvfsClearVirtualMappings();
  std::error_code ec;
  sfs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------------
// directory listings of mapped folders (hooks/dirlisting.cpp)

namespace
{
namespace sfs = std::filesystem;

struct ListedEntry
{
  std::wstring name;
  LONGLONG size;
  bool operator<(const ListedEntry& o) const { return name < o.name; }
  bool operator==(const ListedEntry& o) const
  {
    return name == o.name && size == o.size;
  }
};

void PrintTo(const ListedEntry& e, std::ostream* os)
{
  *os << ush::string_cast<std::string>(e.name.size() > 24 ? e.name.substr(0, 4) + L"..."
                                                          : e.name,
                                       ush::CodePage::UTF8)
      << ":" << e.size;
}

// compares two sorted listings and names what one has and the other lacks
::testing::AssertionResult sameListing(const std::vector<ListedEntry>& expected,
                                       const std::vector<ListedEntry>& actual)
{
  std::vector<ListedEntry> missing, extra;
  std::set_difference(expected.begin(), expected.end(), actual.begin(), actual.end(),
                      std::back_inserter(missing),
                      [](auto& a, auto& b) { return std::tie(a.name, a.size) < std::tie(b.name, b.size); });
  std::set_difference(actual.begin(), actual.end(), expected.begin(), expected.end(),
                      std::back_inserter(extra),
                      [](auto& a, auto& b) { return std::tie(a.name, a.size) < std::tie(b.name, b.size); });
  if (missing.empty() && extra.empty()) {
    return ::testing::AssertionSuccess();
  }
  auto r = ::testing::AssertionFailure();
  r << "missing:";
  for (auto& e : missing) {
    r << " " << ::testing::PrintToString(e);
  }
  r << " extra:";
  for (auto& e : extra) {
    r << " " << ::testing::PrintToString(e);
  }
  return r;
}

void writeSized(const sfs::path& p, size_t size)
{
  sfs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << std::string(size, 'x');
}

std::wstring repeated(size_t n, wchar_t c, const wchar_t* suffix)
{
  return std::wstring(n, c) + suffix;
}

// a disk folder with two mods mapped into it, as Mod Organizer maps them
class DirListingTest : public USVFSTest
{
public:
  void SetUp() override
  {
    USVFSTest::SetUp();
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    m_root = sfs::path(temp) / L"usvfs_dirlisting_test";
    sfs::remove_all(m_root);
    m_disk = m_root / L"disk";
    writeSized(m_disk / L"a.txt", 1);
    writeSized(m_disk / L"shadow.txt", 1);
    writeSized(m_disk / L"sub" / L"x.txt", 1);
    writeSized(m_disk / repeated(180, L'd', L".txt"), 1);

    const sfs::path modA = m_root / L"modA";
    const sfs::path modB = m_root / L"modB";
    writeSized(modA / L"shadow.txt", 20);
    writeSized(modA / L"Shared.dat", 5);
    writeSized(modA / L"vdir" / L"inner.txt", 3);
    writeSized(modB / L"shared.DAT", 7);
    writeSized(modB / repeated(150, L'v', L".txt"), 9);
    for (int i = 1; i <= 40; ++i) {
      writeSized(modA / (L"m" + std::to_wstring(i) + L".txt"), 100 + i);
      writeSized(modB / (L"b" + std::to_wstring(i) + L".nif"), 200 + i);
    }

    auto params = defaultUsvfsParams();
    m_context.reset(usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
    auto& tree = m_context->redirectionTable();
    // modA below modB: the later mapping of a name wins
    for (const sfs::path& mod : {modA, modB}) {
      for (const auto& e : sfs::directory_iterator(mod)) {
        const std::string target =
            ush::string_cast<std::string>(e.path().wstring(), ush::CodePage::UTF8);
        const sfs::path virtualPath = m_disk / e.path().filename();
        if (e.is_directory()) {
          tree.addDirectory(virtualPath.wstring(),
                            usvfs::RedirectionDataLocal(target + "\\"),
                            usvfs::shared::FLAG_DIRECTORY);
        } else {
          tree.addFile(virtualPath.wstring(), usvfs::RedirectionDataLocal(target));
        }
      }
    }

    m_expected = {{L".", 0},
                  {L"..", 0},
                  {L"a.txt", 1},
                  {L"shadow.txt", 20},
                  {L"Shared.dat", 7},
                  {L"sub", 0},
                  {L"vdir", 0},
                  {repeated(180, L'd', L".txt"), 1},
                  {repeated(150, L'v', L".txt"), 9}};
    for (int i = 1; i <= 40; ++i) {
      m_expected.push_back({L"m" + std::to_wstring(i) + L".txt", 100 + i});
      m_expected.push_back({L"b" + std::to_wstring(i) + L".nif", 200 + i});
    }
    std::sort(m_expected.begin(), m_expected.end());
  }

  void TearDown() override
  {
    m_context.reset();
    std::error_code ec;
    sfs::remove_all(m_root, ec);
    USVFSTest::TearDown();
  }

  HANDLE openDisk()
  {
    return hooked_NtOpenFile(m_disk.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE,
                             FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  }

  // one query; appends what it returned and gives its status
  static NTSTATUS queryOnce(HANDLE h, std::vector<BYTE>& buffer, bool single,
                            bool restart, LPCWSTR pattern, bool ex,
                            std::vector<ListedEntry>& out, size_t* records = nullptr,
                            HANDLE event = nullptr, PIO_APC_ROUTINE apc = nullptr,
                            PVOID apcContext = nullptr)
  {
    IO_STATUS_BLOCK status{};
    std::optional<usvfs::UnicodeString> name;
    if (pattern) {
      name.emplace(pattern);
    }
    PUNICODE_STRING fileName = name ? static_cast<PUNICODE_STRING>(*name) : nullptr;
    NTSTATUS res;
    if (ex) {
      res = usvfs::hook_NtQueryDirectoryFileEx(
          h, event, apc, apcContext, &status, buffer.data(),
          static_cast<ULONG>(buffer.size()), FileFullDirectoryInformation,
          (single ? SL_RETURN_SINGLE_ENTRY : 0) | (restart ? SL_RESTART_SCAN : 0),
          fileName);
    } else {
      res = usvfs::hook_NtQueryDirectoryFile(
          h, event, apc, apcContext, &status, buffer.data(),
          static_cast<ULONG>(buffer.size()), FileFullDirectoryInformation, single,
          fileName, restart);
    }
    if (res != STATUS_SUCCESS) {
      return res;
    }
    EXPECT_EQ(STATUS_SUCCESS, status.Status);
    EXPECT_LE(status.Information, buffer.size());
    const size_t nameOffset = offsetof(FILE_FULL_DIR_INFORMATION, FileName);
    size_t offset           = 0;
    size_t count            = 0;
    for (;;) {
      EXPECT_EQ(0u, offset % 8) << "records start at 8-byte boundaries";
      FILE_FULL_DIR_INFORMATION info;
      std::memcpy(&info, buffer.data() + offset, sizeof(info));
      EXPECT_LE(offset + nameOffset + info.FileNameLength, status.Information);
      std::wstring entry(info.FileNameLength / sizeof(wchar_t), L'\0');
      std::memcpy(entry.data(), buffer.data() + offset + nameOffset,
                  info.FileNameLength);
      const bool isDir = (info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
      out.push_back({entry, isDir ? 0 : info.EndOfFile.QuadPart});
      ++count;
      if (info.NextEntryOffset == 0) {
        break;
      }
      offset += info.NextEntryOffset;
    }
    if (records) {
      *records = count;
    }
    return res;
  }

  static std::vector<ListedEntry> listAll(HANDLE h, size_t bufferSize, bool single,
                                          LPCWSTR pattern = nullptr, bool ex = false)
  {
    std::vector<BYTE> buffer(bufferSize);
    std::vector<ListedEntry> out;
    bool first = true;
    for (int guard = 0; guard < 10000; ++guard) {
      size_t records     = 0;
      const NTSTATUS res = queryOnce(h, buffer, single, false,
                                     first ? pattern : nullptr, ex, out, &records);
      first              = false;
      if (res != STATUS_SUCCESS) {
        EXPECT_TRUE(res == STATUS_NO_MORE_FILES || res == STATUS_NO_SUCH_FILE)
            << std::hex << res;
        break;
      }
      if (single) {
        EXPECT_EQ(1u, records);
      }
    }
    std::sort(out.begin(), out.end());
    return out;
  }

  sfs::path m_root;
  sfs::path m_disk;
  std::unique_ptr<usvfs::HookContext> m_context;
  std::vector<ListedEntry> m_expected;
};

}  // namespace

TEST_F(DirListingTest, ListsDiskAndMappedEntriesOnceWithPriority)
{
  for (size_t bufferSize : {size_t{1024}, size_t{4096}, size_t{65536}}) {
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    EXPECT_TRUE(sameListing(m_expected, listAll(h, bufferSize, false))) << bufferSize;
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, ExEntryPoint)
{
  HANDLE h = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_TRUE(sameListing(m_expected, listAll(h, 4096, false, nullptr, true)));
  usvfs::hook_NtClose(h);
}

TEST_F(DirListingTest, SingleEntryQueries)
{
  for (bool ex : {false, true}) {
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    EXPECT_TRUE(sameListing(m_expected, listAll(h, 4096, true, nullptr, ex)));
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, RestartListsEverythingAgain)
{
  HANDLE h = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  std::vector<BYTE> buffer(1024);
  std::vector<ListedEntry> partial;
  for (int i = 0; i < 3; ++i) {
    ASSERT_EQ(STATUS_SUCCESS, queryOnce(h, buffer, false, false, nullptr, false, partial));
  }
  std::vector<ListedEntry> again;
  ASSERT_EQ(STATUS_SUCCESS, queryOnce(h, buffer, false, true, nullptr, false, again));
  std::vector<ListedEntry> rest = listAll(h, 1024, false);
  again.insert(again.end(), rest.begin(), rest.end());
  std::sort(again.begin(), again.end());
  EXPECT_TRUE(sameListing(m_expected, again));
  usvfs::hook_NtClose(h);
}

TEST_F(DirListingTest, PatternsFilterDiskAndMappedEntries)
{
  auto expectedFor = [&](auto pred) {
    std::vector<ListedEntry> r;
    std::copy_if(m_expected.begin(), m_expected.end(), std::back_inserter(r), pred);
    return r;
  };
  {
    HANDLE h = openDisk();
    EXPECT_EQ(expectedFor([](const ListedEntry& e) {
                return e.name.size() >= 2 && e.name[0] == L'm' && e.name[1] == L'1';
              }),
              listAll(h, 4096, false, L"m1*"));
    usvfs::hook_NtClose(h);
  }
  {
    HANDLE h = openDisk();
    EXPECT_EQ(expectedFor([](const ListedEntry& e) {
                return e.name.ends_with(L".nif");
              }),
              listAll(h, 4096, false, L"*.NIF"));
    usvfs::hook_NtClose(h);
  }
  {
    // an exact name, in another case: the mapped file shadows the one on disk
    HANDLE h = openDisk();
    EXPECT_EQ((std::vector<ListedEntry>{{L"shadow.txt", 20}}),
              listAll(h, 4096, true, L"SHADOW.TXT"));
    usvfs::hook_NtClose(h);
  }
  {
    HANDLE h = openDisk();
    EXPECT_TRUE(listAll(h, 4096, false, L"nothing*.xyz").empty());
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, BufferTooSmallKeepsTheEntryForTheNextQuery)
{
  const size_t nameOffset = offsetof(FILE_FULL_DIR_INFORMATION, FileName);
  for (const std::wstring& name :
       {repeated(150, L'v', L".txt"), repeated(180, L'd', L".txt")}) {
    if (underWine() && name[0] == L'd') {
      continue;  // Wine's own NtQueryDirectoryFile drops a disk entry that did not fit
    }
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    std::vector<BYTE> tiny(nameOffset + 16);
    IO_STATUS_BLOCK status{};
    usvfs::UnicodeString pattern(name.c_str());
    const NTSTATUS res = usvfs::hook_NtQueryDirectoryFile(
        h, nullptr, nullptr, nullptr, &status, tiny.data(),
        static_cast<ULONG>(tiny.size()), FileFullDirectoryInformation, FALSE,
        static_cast<PUNICODE_STRING>(pattern), FALSE);
    EXPECT_EQ(STATUS_BUFFER_OVERFLOW, res);
    FILE_FULL_DIR_INFORMATION info;
    std::memcpy(&info, tiny.data(), sizeof(info));
    EXPECT_EQ(name.size() * sizeof(wchar_t), info.FileNameLength)
        << "a partial record tells the full name length";
    // the same entry comes whole with a buffer that holds it
    std::vector<BYTE> large(4096);
    std::vector<ListedEntry> out;
    EXPECT_EQ(STATUS_SUCCESS, queryOnce(h, large, false, false, nullptr, false, out))
        << (name[0] == L'v' ? "the mapped entry" : "the disk entry");
    EXPECT_FALSE(out.empty());
    if (!out.empty()) {
      EXPECT_EQ(name, out.front().name);
    }
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, ManySourceFolders)
{
  // 30 more mods with 30 files each, half of them overriding the mod below
  auto& tree = m_context->redirectionTable();
  std::map<std::wstring, LONGLONG> expected;
  for (const auto& e : m_expected) {
    expected[e.name] = e.size;
  }
  for (int m = 0; m < 30; ++m) {
    const sfs::path mod = m_root / (L"many" + std::to_wstring(m));
    for (int f = 0; f < 30; ++f) {
      const int owner = (f % 2 == 0 && m > 0) ? m - 1 : m;
      const std::wstring name =
          L"p" + std::to_wstring(owner) + L"_" + std::to_wstring(f) + L".dat";
      writeSized(mod / name, m * 100 + f);
      tree.addFile((m_disk / name).wstring(),
                   usvfs::RedirectionDataLocal(ush::string_cast<std::string>(
                       (mod / name).wstring(), ush::CodePage::UTF8)));
      expected[name] = m * 100 + f;
    }
  }
  std::vector<ListedEntry> want;
  for (const auto& [n, s] : expected) {
    want.push_back({n, s});
  }
  std::sort(want.begin(), want.end());
  for (size_t bufferSize : {size_t{600}, size_t{65536}}) {
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    EXPECT_TRUE(sameListing(want, listAll(h, bufferSize, false))) << bufferSize;
    usvfs::hook_NtClose(h);
  }
}

// one query in the given class; appends the names it returned and gives its status
static NTSTATUS queryNames(HANDLE h, std::vector<BYTE>& buffer,
                           FILE_INFORMATION_CLASS informationClass, bool single,
                           std::vector<std::wstring>& out);

TEST_F(DirListingTest, ManySourceFoldersChangeClassMidway)
{
  // enough mod folders for the listing to read them on several threads; the class of
  // the queries changes while their entries are given out, which reads them again
  auto& tree = m_context->redirectionTable();
  std::set<std::wstring> want;
  for (const auto& e : m_expected) {
    want.insert(e.name);
  }
  for (int m = 0; m < 40; ++m) {
    const sfs::path mod = m_root / (L"class" + std::to_wstring(m));
    for (int f = 0; f < 6; ++f) {
      const std::wstring name =
          L"c" + std::to_wstring(m) + L"_" + std::to_wstring(f) + L".dat";
      writeSized(mod / name, f);
      tree.addFile((m_disk / name).wstring(),
                   usvfs::RedirectionDataLocal(ush::string_cast<std::string>(
                       (mod / name).wstring(), ush::CodePage::UTF8)));
      want.insert(name);
    }
  }
  const FILE_INFORMATION_CLASS classes[] = {
      FileFullDirectoryInformation, FileNamesInformation, FileBothDirectoryInformation};
  for (size_t bufferSize : {size_t{1024}, size_t{65536}}) {
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    std::vector<BYTE> buffer(bufferSize);
    std::vector<std::wstring> got;
    for (int i = 0; i < 10000; ++i) {
      const NTSTATUS res = queryNames(h, buffer, classes[i % 3], false, got);
      if (res != STATUS_SUCCESS) {
        EXPECT_EQ(STATUS_NO_MORE_FILES, res) << std::hex << res;
        break;
      }
    }
    EXPECT_EQ(want.size(), got.size()) << bufferSize;
    EXPECT_EQ(want, std::set<std::wstring>(got.begin(), got.end())) << bufferSize;
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, FolderOnlyInAModOpenedForSearch)
{
  // vdir is not on disk: the caller's handle goes to modA's folder, and its entries are
  // listed from there, as FindFirstFileEx lists them
  const sfs::path vdir = m_disk / L"vdir";
  for (int round = 0; round < 2; ++round) {
    HANDLE h = hooked_NtOpenFile(vdir.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                                     FILE_OPEN_FOR_BACKUP_INTENT);
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    const std::vector<ListedEntry> want = {{L".", 0}, {L"..", 0}, {L"inner.txt", 3}};
    EXPECT_TRUE(sameListing(want, listAll(h, 4096, round == 1)));
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, OpensRelativeToAFolderHandle)
{
  auto openRelative = [](HANDLE root, LPCWSTR name, HANDLE& opened) {
    usvfs::UnicodeString unicodeName(name);
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length        = sizeof(attributes);
    attributes.RootDirectory = root;
    attributes.ObjectName    = static_cast<PUNICODE_STRING>(unicodeName);
    attributes.Attributes    = 0x40;  // OBJ_CASE_INSENSITIVE
    IO_STATUS_BLOCK status{};
    opened = INVALID_HANDLE_VALUE;
    return usvfs::hook_NtOpenFile(&opened, FILE_READ_DATA | SYNCHRONIZE, &attributes,
                                  &status, FILE_SHARE_READ,
                                  FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  };
  auto sizeOf = [](HANDLE h) {
    LARGE_INTEGER size{};
    ::GetFileSizeEx(h, &size);
    return size.QuadPart;
  };

  // a folder handle usvfs opened: relative names are rerouted on every open, also
  // after the first one found the folder (which is not checked again)
  HANDLE root = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, root);
  for (int round = 0; round < 3; ++round) {
    HANDLE opened;
    ASSERT_EQ(STATUS_SUCCESS, openRelative(root, L"m5.txt", opened)) << round;
    EXPECT_EQ(105, sizeOf(opened));
    usvfs::hook_NtClose(opened);
    ASSERT_EQ(STATUS_SUCCESS, openRelative(root, L"shadow.txt", opened)) << round;
    EXPECT_EQ(20, sizeOf(opened)) << "the mod's file, not the one on disk";
    usvfs::hook_NtClose(opened);
    ASSERT_EQ(STATUS_SUCCESS, openRelative(root, L"a.txt", opened)) << round;
    EXPECT_EQ(1, sizeOf(opened));
    usvfs::hook_NtClose(opened);
  }
  usvfs::hook_NtClose(root);

  // a handle usvfs does not know the path of: relative opens go to the system as they
  // came, every time
  HANDLE unknown = ::CreateFileW(m_disk.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                                 nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, unknown);
  for (int round = 0; round < 2; ++round) {
    HANDLE opened;
    EXPECT_EQ(static_cast<NTSTATUS>(0xC0000034L),  // STATUS_OBJECT_NAME_NOT_FOUND
              openRelative(unknown, L"m5.txt", opened))
        << round;
    ASSERT_EQ(STATUS_SUCCESS, openRelative(unknown, L"shadow.txt", opened)) << round;
    EXPECT_EQ(1, sizeOf(opened)) << "the file on disk";
    usvfs::hook_NtClose(opened);
  }
  ::CloseHandle(unknown);
}

static NTSTATUS queryNames(HANDLE h, std::vector<BYTE>& buffer,
                           FILE_INFORMATION_CLASS informationClass, bool single,
                           std::vector<std::wstring>& out)
{
  size_t lengthOffset, nameOffset;
  switch (informationClass) {
  case FileNamesInformation:
    lengthOffset = offsetof(FILE_NAMES_INFORMATION, FileNameLength);
    nameOffset   = offsetof(FILE_NAMES_INFORMATION, FileName);
    break;
  case FileBothDirectoryInformation:
    lengthOffset = offsetof(FILE_BOTH_DIR_INFORMATION, FileNameLength);
    nameOffset   = offsetof(FILE_BOTH_DIR_INFORMATION, FileName);
    break;
  default:
    lengthOffset = offsetof(FILE_FULL_DIR_INFORMATION, FileNameLength);
    nameOffset   = offsetof(FILE_FULL_DIR_INFORMATION, FileName);
    break;
  }
  IO_STATUS_BLOCK status{};
  const NTSTATUS res = usvfs::hook_NtQueryDirectoryFile(
      h, nullptr, nullptr, nullptr, &status, buffer.data(),
      static_cast<ULONG>(buffer.size()), informationClass, single, nullptr, FALSE);
  if (res != STATUS_SUCCESS) {
    return res;
  }
  size_t offset = 0;
  for (;;) {
    ULONG next, length;
    std::memcpy(&next, buffer.data() + offset, sizeof(next));
    std::memcpy(&length, buffer.data() + offset + lengthOffset, sizeof(length));
    EXPECT_LE(offset + nameOffset + length, status.Information);
    std::wstring name(length / sizeof(wchar_t), L'\0');
    std::memcpy(name.data(), buffer.data() + offset + nameOffset, length);
    out.push_back(name);
    if (next == 0) {
      break;
    }
    offset += next;
  }
  return res;
}

TEST_F(DirListingTest, InformationClassChangesBetweenQueries)
{
  std::vector<std::wstring> want;
  for (const auto& e : m_expected) {
    want.push_back(e.name);
  }
  std::sort(want.begin(), want.end());
  const FILE_INFORMATION_CLASS classes[] = {
      FileFullDirectoryInformation, FileNamesInformation, FileBothDirectoryInformation};
  for (size_t bufferSize : {size_t{200}, size_t{1024}, size_t{4096}}) {
    if (underWine() && bufferSize < 1024) {
      continue;  // disk records that do not fit are dropped by Wine itself
    }
    for (bool single : {false, true}) {
      HANDLE h = openDisk();
      ASSERT_NE(INVALID_HANDLE_VALUE, h);
      std::vector<BYTE> buffer(bufferSize);
      std::vector<std::wstring> got;
      size_t i = 0;
      for (int guard = 0; guard < 1000; ++guard, ++i) {
        const NTSTATUS res = queryNames(h, buffer, classes[i % 3], single, got);
        if (res == STATUS_BUFFER_OVERFLOW) {
          // a record larger than this buffer: take it with a larger one
          std::vector<BYTE> large(4096);
          ASSERT_EQ(STATUS_SUCCESS, queryNames(h, large, classes[i % 3], true, got));
          continue;
        }
        if (res != STATUS_SUCCESS) {
          EXPECT_EQ(STATUS_NO_MORE_FILES, res) << std::hex << res;
          break;
        }
      }
      std::sort(got.begin(), got.end());
      EXPECT_EQ(want, got) << bufferSize << " single " << single;
      usvfs::hook_NtClose(h);
    }
  }
}

TEST_F(DirListingTest, OwnDiskHandleLetsTheFolderBeRenamed)
{
  // opened for a search, as FindFirstFileEx opens: the disk entries are read through
  // a handle of the listing's own. The caller's handle has no data access, so that only
  // the listing's handle can conflict with the opens below.
  const sfs::path moved = m_root / L"moved";
  auto openForSearch = [&] {
    return hooked_NtOpenFile(m_disk.c_str(), FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                                 FILE_OPEN_FOR_BACKUP_INTENT);
  };
  HANDLE h = openForSearch();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  std::vector<BYTE> buffer(256);
  std::vector<ListedEntry> partial;
  ASSERT_EQ(STATUS_SUCCESS, queryOnce(h, buffer, false, false, nullptr, false, partial));
  // while the disk entries are read, the folder can be renamed and renamed back
  EXPECT_TRUE(::MoveFileW(m_disk.c_str(), moved.c_str())) << ::GetLastError();
  EXPECT_TRUE(::MoveFileW(moved.c_str(), m_disk.c_str())) << ::GetLastError();
  usvfs::hook_NtClose(h);

  h = openForSearch();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_TRUE(sameListing(m_expected, listAll(h, 4096, false)));
  // once the disk entries are done, their handle is closed: nothing else reads the
  // folder, and it can be opened for reading without sharing
  HANDLE exclusive =
      ::CreateFileW(m_disk.c_str(), FILE_LIST_DIRECTORY, 0, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  EXPECT_NE(INVALID_HANDLE_VALUE, exclusive) << ::GetLastError();
  if (exclusive != INVALID_HANDLE_VALUE) {
    ::CloseHandle(exclusive);
  }
  usvfs::hook_NtClose(h);
}

namespace
{
struct ApcRecord
{
  int calls     = 0;
  PVOID context = nullptr;
  bool hadStatusBlock = false;
  ULONG reserved      = 1;
};
ApcRecord g_apc;

VOID NTAPI recordApc(PVOID context, PIO_STATUS_BLOCK statusBlock, ULONG reserved)
{
  ++g_apc.calls;
  g_apc.context        = context;
  g_apc.hadStatusBlock = statusBlock != nullptr;
  g_apc.reserved       = reserved;
}
}  // namespace

TEST_F(DirListingTest, EventAndApcOnSynchronousHandle)
{
  for (bool ex : {false, true}) {
    // an event, as some tools pass even on a
    // synchronous handle: the mapped entries are listed and the event is signaled
    HANDLE h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<BYTE> buffer(1024);
    std::vector<ListedEntry> out;
    for (int guard = 0; guard < 1000; ++guard) {
      ::ResetEvent(event);
      const NTSTATUS res =
          queryOnce(h, buffer, false, false, nullptr, ex, out, nullptr, event);
      EXPECT_EQ(WAIT_OBJECT_0, ::WaitForSingleObject(event, 0)) << std::hex << res;
      if (res != STATUS_SUCCESS) {
        EXPECT_EQ(STATUS_NO_MORE_FILES, res) << std::hex << res;
        break;
      }
    }
    std::sort(out.begin(), out.end());
    EXPECT_TRUE(sameListing(m_expected, out)) << "event, ex " << ex;
    ::CloseHandle(event);
    usvfs::hook_NtClose(h);

    // an APC: queued with its context, run on the next alertable wait
    h = openDisk();
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    out.clear();
    int marker = 0;
    int queries = 0;
    for (int guard = 0; guard < 1000; ++guard) {
      g_apc = {};
      const NTSTATUS res = queryOnce(h, buffer, false, false, nullptr, ex, out, nullptr,
                                     nullptr, recordApc, &marker);
      ++queries;
      EXPECT_EQ(0, g_apc.calls) << "the APC waits for an alertable wait";
      ::SleepEx(0, TRUE);
      EXPECT_EQ(1, g_apc.calls);
      EXPECT_EQ(&marker, g_apc.context);
      EXPECT_TRUE(g_apc.hadStatusBlock);
      EXPECT_EQ(0u, g_apc.reserved);
      if (res != STATUS_SUCCESS) {
        EXPECT_EQ(STATUS_NO_MORE_FILES, res) << std::hex << res;
        break;
      }
    }
    EXPECT_GT(queries, 1);
    std::sort(out.begin(), out.end());
    EXPECT_TRUE(sameListing(m_expected, out)) << "apc, ex " << ex;
    usvfs::hook_NtClose(h);
  }
}

TEST_F(DirListingTest, AsynchronousHandleGoesToTheSystem)
{
  // without FILE_SYNCHRONOUS_IO_*, a query with an event is the system's to answer
  if (underWine()) {
    GTEST_SKIP() << "Wine 10 does not list folders asynchronously";
  }
  HANDLE h =hooked_NtOpenFile(m_disk.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_DIRECTORY_FILE);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::vector<BYTE> buffer(65536);
  IO_STATUS_BLOCK status{};
  NTSTATUS res = usvfs::hook_NtQueryDirectoryFile(
      h, event, nullptr, nullptr, &status, buffer.data(),
      static_cast<ULONG>(buffer.size()), FileFullDirectoryInformation, FALSE, nullptr,
      FALSE);
  if (res == STATUS_PENDING) {
    ASSERT_EQ(WAIT_OBJECT_0, ::WaitForSingleObject(event, 5000));
    res = status.Status;
  }
  ASSERT_EQ(STATUS_SUCCESS, res);
  std::vector<std::wstring> names;
  const size_t nameOffset = offsetof(FILE_FULL_DIR_INFORMATION, FileName);
  for (size_t offset = 0;;) {
    FILE_FULL_DIR_INFORMATION info;
    std::memcpy(&info, buffer.data() + offset, sizeof(info));
    names.emplace_back(reinterpret_cast<const wchar_t*>(buffer.data() + offset +
                                                        nameOffset),
                       info.FileNameLength / sizeof(wchar_t));
    if (info.NextEntryOffset == 0) {
      break;
    }
    offset += info.NextEntryOffset;
  }
  EXPECT_NE(names.end(), std::find(names.begin(), names.end(), L"a.txt"));
  EXPECT_EQ(names.end(), std::find(names.begin(), names.end(), L"m1.txt"))
      << "the system lists the disk entries only";
  ::CloseHandle(event);
  usvfs::hook_NtClose(h);
}

TEST_F(DirListingTest, AsynchronousHandleWithoutEventGoesToTheSystem)
{
  // without FILE_SYNCHRONOUS_IO_*, a query with no event and no APC is the system's
  // too: a read of the listing's own on that handle may pend (a folder on a share
  // nearly always does), and the system would then write into memory the listing has
  // let go of. The caller waits on the handle, as the system has it signaled.
  const std::wstring disk = m_disk.wstring();
  // opened as \??\UNC\localhost\C$\...
  const std::wstring share =
      LR"(UNC\localhost\)" + std::wstring(1, disk[0]) + L"$" + disk.substr(2);
  for (const std::wstring& path : {disk, share}) {
    if (underWine() && path == share) {
      continue;  // Wine has no administrative shares
    }
    for (bool ex : {false, true}) {
      HANDLE h = hooked_NtOpenFile(path.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   FILE_DIRECTORY_FILE);
      ASSERT_NE(INVALID_HANDLE_VALUE, h) << path;
      std::vector<std::wstring> names;
      std::vector<BYTE> buffer(4096);
      for (int guard = 0; guard < 1000; ++guard) {
        IO_STATUS_BLOCK status{};
        NTSTATUS res =
            ex ? usvfs::hook_NtQueryDirectoryFileEx(
                     h, nullptr, nullptr, nullptr, &status, buffer.data(),
                     static_cast<ULONG>(buffer.size()), FileFullDirectoryInformation, 0,
                     nullptr)
               : usvfs::hook_NtQueryDirectoryFile(
                     h, nullptr, nullptr, nullptr, &status, buffer.data(),
                     static_cast<ULONG>(buffer.size()), FileFullDirectoryInformation,
                     FALSE, nullptr, FALSE);
        if (res == STATUS_PENDING) {
          ASSERT_EQ(WAIT_OBJECT_0, ::WaitForSingleObject(h, 5000));
          res = status.Status;
        }
        if (res != STATUS_SUCCESS) {
          EXPECT_EQ(STATUS_NO_MORE_FILES, res) << std::hex << res;
          break;
        }
        const size_t nameOffset = offsetof(FILE_FULL_DIR_INFORMATION, FileName);
        for (size_t offset = 0;;) {
          FILE_FULL_DIR_INFORMATION info;
          std::memcpy(&info, buffer.data() + offset, sizeof(info));
          names.emplace_back(reinterpret_cast<const wchar_t*>(buffer.data() + offset +
                                                              nameOffset),
                             info.FileNameLength / sizeof(wchar_t));
          if (info.NextEntryOffset == 0) {
            break;
          }
          offset += info.NextEntryOffset;
        }
      }
      EXPECT_NE(names.end(), std::find(names.begin(), names.end(), L"a.txt"))
          << path << " ex " << ex;
      EXPECT_NE(names.end(), std::find(names.begin(), names.end(), L"shadow.txt"))
          << path << " ex " << ex;
      EXPECT_EQ(names.end(), std::find(names.begin(), names.end(), L"m1.txt"))
          << "the system lists the disk entries only: " << path << " ex " << ex;
      usvfs::hook_NtClose(h);
    }
  }
}

// the attribute hooks find a mapped file and a mapped folder however the path is
// spelled: `..`, `.`, doubled and forward separators, `\\?\`, `\\localhost\C$\` and a
// trailing separator on the folder
TEST_F(DirListingTest, AttributesForPathSpellings)
{
  const std::wstring disk = m_disk.wstring();
  ASSERT_GE(disk.size(), 3u);
  ASSERT_EQ(L':', disk[1]);
  const std::wstring afterDrive = disk.substr(2);  // \Users\...\disk
  std::wstring forward          = disk;
  std::replace(forward.begin(), forward.end(), L'\\', L'/');

  // m1.txt and Shared.dat exist only in the mods (101 and 7 bytes)
  const std::pair<std::wstring, DWORD> files[] = {
      {disk + LR"(\m1.txt)", 101},
      {disk + LR"(\sub\..\m1.txt)", 101},
      {disk + LR"(\sub\x\..\..\.\m1.txt)", 101},
      {disk + LR"(\\m1.txt)", 101},
      {forward + L"/m1.txt", 101},
      {LR"(\\?\)" + disk + LR"(\m1.txt)", 101},
      {LR"(\\?\)" + disk + LR"(\sub\..\SHARED.DAT)", 7},
      {LR"(\\localhost\)" + std::wstring(1, disk[0]) + L"$" + afterDrive + LR"(\m1.txt)",
       101},
      {disk + LR"(\..\disk\Shared.dat)", 7},
  };
  for (const auto& [path, size] : files) {
    const std::string name = ush::string_cast<std::string>(path, ush::CodePage::UTF8);
    const DWORD attributes = usvfs::hook_GetFileAttributesW(path.c_str());
    ASSERT_NE(INVALID_FILE_ATTRIBUTES, attributes) << name;
    EXPECT_EQ(0u, attributes & FILE_ATTRIBUTE_DIRECTORY) << name;

    WIN32_FILE_ATTRIBUTE_DATA data{};
    ASSERT_TRUE(usvfs::hook_GetFileAttributesExW(path.c_str(), GetFileExInfoStandard,
                                                 &data))
        << name;
    EXPECT_EQ(size, data.nFileSizeLow) << name;
  }

  for (const std::wstring& path :
       {disk + LR"(\vdir)", disk + LR"(\vdir\)", disk + LR"(\vdir\\)",
        disk + LR"(\vdir\.)", forward + L"/vdir/", LR"(\\?\)" + disk + LR"(\vdir\)"}) {
    const DWORD attributes = usvfs::hook_GetFileAttributesW(path.c_str());
    ASSERT_NE(INVALID_FILE_ATTRIBUTES, attributes)
        << ush::string_cast<std::string>(path, ush::CodePage::UTF8);
    EXPECT_NE(0u, attributes & FILE_ATTRIBUTE_DIRECTORY);
  }

  // not mapped and not on disk, nor above the root
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((disk + LR"(\sub\m1.txt)").c_str()));
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((disk + LR"(\m1.txt\..\nope.txt)").c_str()));
}

// ---------------------------------------------------------------------------------
// rarer shapes of mappings, handles and shared state

static std::string utf8(const std::wstring& s)
{
  return ush::string_cast<std::string>(s, ush::CodePage::UTF8);
}

// a long-path program finds a mapped file whose own name takes the full path past
// MAX_PATH while its folder stays under it, and a file whose name ends in a dot or a
// space (which only a \\?\ path can name)
TEST_F(DirListingTest, LongAndTrailingNamesAreFound)
{
  auto& tree             = m_context->redirectionTable();
  const std::wstring disk = m_disk.wstring();
  ASSERT_LT(disk.size(), size_t{MAX_PATH - 20});
  const std::wstring longName = std::wstring(MAX_PATH - disk.size() + 10, L'q') + L".txt";
  writeSized(m_root / L"src" / L"long.txt", 11);
  writeSized(m_root / L"src" / L"dot.txt", 12);
  writeSized(m_root / L"src" / L"space.txt", 13);
  const std::pair<std::wstring, std::pair<const wchar_t*, DWORD>> files[] = {
      {longName, {L"long.txt", 11}},
      {L"ends with a dot.", {L"dot.txt", 12}},
      {L"ends with a space ", {L"space.txt", 13}},
  };
  for (const auto& [name, source] : files) {
    tree.addFile(disk + L"\\" + name,
                 usvfs::RedirectionDataLocal(utf8((m_root / L"src" / source.first).wstring())));
  }
  for (const auto& [name, source] : files) {
    const std::wstring path = LR"(\\?\)" + disk + L"\\" + name;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    EXPECT_TRUE(usvfs::hook_GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        << utf8(name);
    EXPECT_EQ(source.second, data.nFileSizeLow) << utf8(name);

    // the NT form of the same path, as CreateFileW hands it to NtOpenFile
    HANDLE h = hooked_NtOpenFile((disk + L"\\" + name).c_str(), FILE_GENERIC_READ,
                                 FILE_SHARE_READ, FILE_NON_DIRECTORY_FILE);
    EXPECT_NE(INVALID_HANDLE_VALUE, h) << utf8(name);
    if (h != INVALID_HANDLE_VALUE) {
      EXPECT_EQ(source.second, ::GetFileSize(h, nullptr)) << utf8(name);
      usvfs::hook_NtClose(h);
    }
  }
}

// a folder that nothing of the mods is in is listed by the system itself: whole, by
// pattern, one entry at a time and again after a restart
TEST_F(DirListingTest, AFolderOutsideTheTreeIsListedAsOnDisk)
{
  const sfs::path plain = m_root / L"plain folder";
  writeSized(plain / L"one.txt", 1);
  writeSized(plain / L"two.nif", 2);
  writeSized(plain / L"inner" / L"three.txt", 3);
  std::vector<ListedEntry> want = {
      {L".", 0}, {L"..", 0}, {L"inner", 0}, {L"one.txt", 1}, {L"two.nif", 2}};
  const auto open = [&] {
    return hooked_NtOpenFile(plain.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE,
                             FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
  };
  HANDLE h = open();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_TRUE(sameListing(want, listAll(h, 4096, false)));
  usvfs::hook_NtClose(h);

  h = open();
  EXPECT_TRUE(sameListing(want, listAll(h, 4096, true, nullptr, true)));
  // a restart lists it all again
  std::vector<BYTE> buffer(4096);
  std::vector<ListedEntry> again;
  EXPECT_EQ(STATUS_SUCCESS, queryOnce(h, buffer, false, true, nullptr, false, again));
  EXPECT_FALSE(again.empty());
  usvfs::hook_NtClose(h);

  h = open();
  EXPECT_TRUE(sameListing({{L"two.nif", 2}}, listAll(h, 4096, false, L"*.nif")));
  usvfs::hook_NtClose(h);
}

// a folder that only a mod has, moved to a place written as a \\?\ path and then as
// a path relative to the working folder, is found at its new place
TEST_F(DirListingTest, AMovedFolderIsFoundWhereverTheMoveSaidItGoes)
{
  const std::wstring disk = m_disk.wstring();
  const auto sizeOf = [](const std::wstring& path) -> DWORD {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!usvfs::hook_GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
      return 0;
    }
    return data.nFileSizeLow;
  };
  // its file has a node of its own, as MO2's recursive links give every file
  m_context->redirectionTable().addFile(
      disk + LR"(\vdir\inner.txt)",
      usvfs::RedirectionDataLocal(utf8((m_root / L"modA" / L"vdir" / L"inner.txt").wstring())));
  ASSERT_EQ(3u, sizeOf(disk + LR"(\vdir\inner.txt)"));

  ASSERT_TRUE(usvfs::hook_MoveFileExW((disk + LR"(\vdir)").c_str(),
                                      (LR"(\\?\)" + disk + LR"(\moved)").c_str(), 0));
  EXPECT_EQ(3u, sizeOf(disk + LR"(\moved\inner.txt)"));
  EXPECT_EQ(0u, sizeOf(disk + LR"(\vdir\inner.txt)"));

  wchar_t previous[MAX_PATH];
  ASSERT_NE(0u, ::GetCurrentDirectoryW(MAX_PATH, previous));
  ASSERT_TRUE(::SetCurrentDirectoryW(disk.c_str()));
  const BOOL moved = usvfs::hook_MoveFileExW(L"moved", L"again", 0);
  ::SetCurrentDirectoryW(previous);
  ASSERT_TRUE(moved);
  EXPECT_EQ(3u, sizeOf(disk + LR"(\again\inner.txt)"));
  EXPECT_EQ(0u, sizeOf(disk + LR"(\moved\inner.txt)"));
}

TEST_F(DirListingTest, MappedEntriesWithOddSources)
{
  auto& tree = m_context->redirectionTable();
  // a mod folder that went away after it was mapped
  const sfs::path gone = m_root / L"gone";
  writeSized(gone / L"gone.txt", 1);
  tree.addFile((m_disk / L"gone.txt").wstring(),
               usvfs::RedirectionDataLocal(utf8((gone / L"gone.txt").wstring())));
  sfs::remove_all(gone);
  // a mapped file whose folder is a file
  writeSized(m_root / L"plain", 1);
  tree.addFile((m_disk / L"under.txt").wstring(),
               usvfs::RedirectionDataLocal(
                   utf8((m_root / L"plain" / L"under.txt").wstring())));
  // a target without any separator names no folder
  tree.addFile((m_disk / L"nosep.txt").wstring(),
               usvfs::RedirectionDataLocal("nosep.txt"));
  // a target right under the root of a drive
  wchar_t windows[MAX_PATH];
  ASSERT_NE(0u, ::GetWindowsDirectoryW(windows, MAX_PATH));
  tree.addFile((m_disk / L"windir").wstring(),
               usvfs::RedirectionDataLocal(utf8(windows)));
  // a mod folder with a path longer than MAX_PATH
  sfs::path deep = m_root / L"long";
  while (deep.wstring().size() < MAX_PATH + 20) {
    deep /= std::wstring(60, L'p');
  }
  writeSized(sfs::path(LR"(\\?\)" + deep.wstring()) / L"deep.txt", 6);
  tree.addFile((m_disk / L"deep.txt").wstring(),
               usvfs::RedirectionDataLocal(utf8((deep / L"deep.txt").wstring())));
  // a folder of the tree without a target: its own path is listed
  tree.addDirectory((m_disk / L"sub").wstring(), usvfs::RedirectionDataLocal(""),
                    usvfs::shared::FLAG_DIRECTORY);

  auto want = m_expected;
  want.push_back({L"windir", 0});
  want.push_back({L"deep.txt", 6});
  std::sort(want.begin(), want.end());
  HANDLE h = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_TRUE(sameListing(want, listAll(h, 4096, false)));
  usvfs::hook_NtClose(h);

  std::error_code ec;
  sfs::remove_all(sfs::path(LR"(\\?\)" + (m_root / L"long").wstring()), ec);
}

TEST_F(DirListingTest, NamesThatFoldAlikeAreListedOnce)
{
  // the tree tells these two names apart, a listing does not
  auto& tree = m_context->redirectionTable();
  // addFile() below runs in this program, whose copy of Boost.Filesystem writes the
  // names as UTF-8 only once a tree was made here too
  usvfs::RedirectionTreeContainer("usvfs_names_" +
                                  std::to_string(::GetCurrentProcessId()));
  const sfs::path lower = m_root / L"lower" / L"\u00e4.txt";
  const sfs::path upper = m_root / L"upper" / L"\u00c4.txt";
  writeSized(lower, 2);
  writeSized(upper, 2);
  tree.addFile((m_disk / lower.filename()).wstring(),
               usvfs::RedirectionDataLocal(utf8(lower.wstring())));
  tree.addFile((m_disk / upper.filename()).wstring(),
               usvfs::RedirectionDataLocal(utf8(upper.wstring())));
  HANDLE h = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  size_t found = 0;
  for (const auto& e : listAll(h, 4096, false)) {
    if (e.name == L"\u00e4.txt" || e.name == L"\u00c4.txt") {
      ++found;
    }
  }
  EXPECT_EQ(1u, found);
  usvfs::hook_NtClose(h);
}

TEST_F(DirListingTest, ApcContextWithoutARoutineGoesToTheSystem)
{
  HANDLE h = openDisk();
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  std::vector<BYTE> buffer(4096);
  std::vector<ListedEntry> out;
  int context = 0;
  ASSERT_EQ(STATUS_SUCCESS, queryOnce(h, buffer, false, false, nullptr, false, out,
                                      nullptr, nullptr, nullptr, &context));
  // ntdll lists the disk only
  EXPECT_TRUE(std::none_of(out.begin(), out.end(), [](const ListedEntry& e) {
    return e.name == L"Shared.dat";
  }));
  usvfs::hook_NtClose(h);
}

TEST_F(USVFSTest, OpenRelativeToAnUntrackedHandleWithoutAName)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  wchar_t temp[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  // opened past the hooks, so usvfs does not know its path
  HANDLE folder = ::CreateFileW(temp, FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                                nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, folder);

  // an empty name relative to a folder opens that folder again; no text either, or no
  // name at all, which usvfs used to read when it logged it
  UNICODE_STRING empty{0, 0, nullptr};
  for (PUNICODE_STRING name : {&empty, static_cast<PUNICODE_STRING>(nullptr)}) {
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length        = sizeof(attributes);
    attributes.RootDirectory = folder;
    attributes.ObjectName    = name;
    IO_STATUS_BLOCK status{};
    HANDLE opened = INVALID_HANDLE_VALUE;
    NTSTATUS res  = usvfs::hook_NtCreateFile(
        &opened, FILE_LIST_DIRECTORY | SYNCHRONIZE, &attributes, &status, nullptr,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
        1,  // FILE_OPEN
        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
    if (name != nullptr) {
      EXPECT_EQ(STATUS_SUCCESS, res);
    }
    if (res == STATUS_SUCCESS) {
      usvfs::hook_NtClose(opened);
    }
    res = usvfs::hook_NtOpenFile(&opened, FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                 &attributes, &status,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    if (name != nullptr) {
      EXPECT_EQ(STATUS_SUCCESS, res);
    }
    if (res == STATUS_SUCCESS) {
      usvfs::hook_NtClose(opened);
    }
  }
  ::CloseHandle(folder);
}

TEST_F(USVFSTest, SharedParametersOfTheLastUser)
{
  const char* instance = "usvfs_test_users";
  auto params          = defaultUsvfsParams(instance);
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  {
    usvfs::shared::SharedMemoryT memory(boost::interprocess::open_only, instance);
    auto* shared = memory.find<usvfs::SharedParameters>("parameters").first;
    ASSERT_NE(nullptr, shared);
    EXPECT_EQ(instance, shared->instanceName());

    // a process that is not in the list can't leave it
    const size_t processes = shared->registeredProcessCount();
    shared->unregisterProcess(0xfffffff0);
    EXPECT_EQ(processes, shared->registeredProcessCount());

    // neither the program nor its command line is on the blacklist
    shared->blacklistExecutable("never.exe");
    EXPECT_FALSE(shared->executableBlacklisted(R"(C:\a\b.exe)", "b.exe -x"));
    EXPECT_TRUE(shared->executableBlacklisted(R"(C:\a\never.exe)", ""));
    shared->clearExecutableBlacklist();

    // the parameters count one user from their creation, and this context
    EXPECT_EQ(2u, shared->userCount());
    EXPECT_EQ(3u, shared->userConnected());
    EXPECT_EQ(3u, shared->userCount());
    EXPECT_EQ(2u, shared->userDisconnected());

    // the other user the parameters count goes away: this context is the last one,
    // and removes the tree as it goes
    shared->userDisconnected();
    EXPECT_EQ(1u, shared->userCount());
  }
  context.reset();
}

TEST_F(USVFSTest, SetCurrentDirectoryFollowsAMappedProgram)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  wchar_t temp[MAX_PATH], program[MAX_PATH], before[MAX_PATH], now[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  GetModuleFileNameW(nullptr, program, MAX_PATH);
  const std::filesystem::path root = std::filesystem::path(temp) / L"usvfs_cwd_test";
  const std::filesystem::path real = root / L"real";
  const std::wstring missing       = (root / L"not-there").wstring();
  std::filesystem::create_directories(real);
  // the path usvfs looks up for a folder that does not exist: the folder with the
  // program's path appended to it
  const boost::filesystem::path looked = boost::filesystem::path(missing) / program;
  context->redirectionTable().addFile(
      looked.wstring(),
      usvfs::RedirectionDataLocal(utf8((real / L"program.exe").wstring())));

  ASSERT_NE(0u, ::GetCurrentDirectoryW(MAX_PATH, before));
  EXPECT_TRUE(usvfs::hook_SetCurrentDirectoryW(missing.c_str())) << ::GetLastError();
  ASSERT_NE(0u, ::GetCurrentDirectoryW(MAX_PATH, now));
  std::error_code ec;
  EXPECT_TRUE(std::filesystem::equivalent(now, real, ec));
  EXPECT_TRUE(usvfs::hook_SetCurrentDirectoryW(before));
  std::filesystem::remove_all(root, ec);
}

// ---------------------------------------------------------------------------------
// nested hook calls, failures around injection, the exports old controllers use

namespace
{
namespace sfs = std::filesystem;

// a folder of a test's own under %TEMP%, gone when it ends
struct ScratchFolder
{
  sfs::path path;
  explicit ScratchFolder(const wchar_t* name)
  {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    path = sfs::path(temp) / name;
    std::error_code ec;
    sfs::remove_all(path, ec);
    sfs::create_directories(path);
  }
  ~ScratchFolder()
  {
    std::error_code ec;
    sfs::remove_all(path, ec);
  }
};

std::string narrow(const std::wstring& s)
{
  return ush::string_cast<std::string>(s, ush::CodePage::UTF8);
}

// usvfs' library in this build and the proxy that injects into the other bitness
#ifdef _WIN64
constexpr const wchar_t* OwnUsvfsDll = L"usvfs_x64.dll";
constexpr const wchar_t* OtherProxy  = L"usvfs_proxy_x86.exe";
#else
constexpr const wchar_t* OwnUsvfsDll = L"usvfs_x86.dll";
constexpr const wchar_t* OtherProxy  = L"usvfs_proxy_x64.exe";
#endif

// one module's import of a Windows function goes to `replacement` while this lives
class ImportHook
{
public:
  ImportHook(HMODULE module, const char* function, void* replacement)
  {
    const auto base = reinterpret_cast<BYTE*>(module);
    const auto dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    const auto nt   = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& directory =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    auto import =
        reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (; import->Name != 0 && m_slot == nullptr; ++import) {
      auto name =
          reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
      auto slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
      for (; name->u1.AddressOfData != 0; ++name, ++slot) {
        if (!IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) &&
            std::strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                            base + name->u1.AddressOfData)
                            ->Name,
                        function) == 0) {
          m_slot = &slot->u1.Function;
          break;
        }
      }
    }
    if (m_slot != nullptr) {
      m_real = *m_slot;
      write(reinterpret_cast<Slot>(replacement));
    }
  }
  ~ImportHook()
  {
    if (m_slot != nullptr) {
      write(m_real);
    }
  }
  ImportHook(const ImportHook&)            = delete;
  ImportHook& operator=(const ImportHook&) = delete;

  bool placed() const { return m_slot != nullptr; }
  template <class F>
  F real() const
  {
    return reinterpret_cast<F>(m_real);
  }

private:
  // the import slot: 4 bytes in the 32-bit build, 8 in the 64-bit one
  using Slot = decltype(IMAGE_THUNK_DATA{}.u1.Function);

  void write(Slot value)
  {
    DWORD protection = 0;
    VirtualProtect(m_slot, sizeof(*m_slot), PAGE_READWRITE, &protection);
    *m_slot = value;
    VirtualProtect(m_slot, sizeof(*m_slot), protection, &protection);
  }

  Slot* m_slot = nullptr;
  Slot m_real  = 0;
};

// the moves and copies made from the progress routine of a copy usvfs is making
struct NestedCalls
{
  sfs::path folder;
  bool made = false;
  std::map<std::string, BOOL> results;
};

DWORD CALLBACK nestedCalls(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER,
                           DWORD, DWORD, HANDLE, HANDLE, LPVOID data)
{
  auto& n = *static_cast<NestedCalls*>(data);
  if (n.made) {
    return PROGRESS_CONTINUE;
  }
  n.made       = true;
  const auto w = [&](const wchar_t* name) {
    return (n.folder / name).wstring();
  };
  const auto a = [&](const char* name) {
    return (n.folder / name).string();
  };
  n.results["MoveFileA"] = usvfs::hook_MoveFileA(a("1").c_str(), a("1m").c_str());
  n.results["MoveFileW"] = usvfs::hook_MoveFileW(w(L"2").c_str(), w(L"2m").c_str());
  n.results["MoveFileExA"] =
      usvfs::hook_MoveFileExA(a("3").c_str(), a("3m").c_str(), 0);
  n.results["MoveFileExW"] =
      usvfs::hook_MoveFileExW(w(L"4").c_str(), w(L"4m").c_str(), 0);
  n.results["MoveFileWithProgressA"] = usvfs::hook_MoveFileWithProgressA(
      a("5").c_str(), a("5m").c_str(), nullptr, nullptr, 0);
  n.results["MoveFileWithProgressW"] = usvfs::hook_MoveFileWithProgressW(
      w(L"6").c_str(), w(L"6m").c_str(), nullptr, nullptr, 0);
  n.results["CopyFileExW"] = usvfs::hook_CopyFileExW(
      w(L"7").c_str(), w(L"7m").c_str(), nullptr, nullptr, nullptr, 0);
  return PROGRESS_CONTINUE;
}
}  // namespace

TEST_F(USVFSTest, MovesAndCopiesFromACopysProgressGoStraightToWindows)
{
  if (underWine()) {
    GTEST_SKIP() << "Wine 10's CopyFileEx does not call the progress routine";
  }
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder folder(L"usvfs_nested_test");
  for (const wchar_t* name : {L"0", L"1", L"2", L"3", L"4", L"5", L"6", L"7"}) {
    writeSized(folder.path / name, 10);
  }
  NestedCalls nested{folder.path};
  EXPECT_TRUE(usvfs::hook_CopyFileExW(
      (folder.path / L"0").c_str(), (folder.path / L"0m").c_str(), &nestedCalls,
      &nested, nullptr, 0));
  EXPECT_EQ(7u, nested.results.size());
  for (const auto& [call, result] : nested.results) {
    EXPECT_TRUE(result) << call;
  }
  for (const wchar_t* name :
       {L"0m", L"1m", L"2m", L"3m", L"4m", L"5m", L"6m", L"7m", L"7"}) {
    EXPECT_TRUE(sfs::exists(folder.path / name)) << narrow(name);
  }
  for (const wchar_t* name : {L"1", L"2", L"3", L"4", L"5", L"6"}) {
    EXPECT_FALSE(sfs::exists(folder.path / name)) << narrow(name);
  }
}

TEST_F(USVFSTest, AMoveOfAMappedFileToNoNameLeavesItWhereItIs)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder folder(L"usvfs_noname_test");
  writeSized(folder.path / L"real.txt", 3);
  const sfs::path seen = folder.path / L"seen.txt";
  context->redirectionTable().addFile(
      seen.wstring(), usvfs::RedirectionDataLocal(
                          narrow((folder.path / L"real.txt").wstring())));
  EXPECT_FALSE(usvfs::hook_MoveFileW(seen.c_str(), L""));
  EXPECT_TRUE(sfs::exists(folder.path / L"real.txt"));
}

TEST_F(USVFSTest, AMappingToALongOrANetworkPathOpensTheFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  // beside this program, not under %TEMP%: that is reached by its share too
  wchar_t program[MAX_PATH];
  GetModuleFileNameW(nullptr, program, MAX_PATH);
  const sfs::path folder = sfs::path(program).parent_path() / L"usvfs_unc_test";
  std::error_code ec;
  sfs::remove_all(folder, ec);
  sfs::create_directories(folder);
  std::ofstream(folder / L"real.txt", std::ios::binary) << "the real one";
  const std::wstring real  = (folder / L"real.txt").wstring();
  const std::wstring share = std::wstring(L"\\\\localhost\\") + real.substr(0, 1) +
                             L"$" + real.substr(2);
  const bool shared = ::GetFileAttributesW(share.c_str()) != INVALID_FILE_ATTRIBUTES;

  ScratchFolder seen(L"usvfs_unc_virtual");
  std::vector<std::pair<std::wstring, std::wstring>> mappings = {
      {L"long.txt", L"\\\\?\\" + real}, {L"nt.txt", L"\\??\\" + real}};
  if (shared) {
    mappings.push_back({L"network.txt", share});
  }
  for (const auto& [name, target] : mappings) {
    const sfs::path at = seen.path / name;
    context->redirectionTable().addFile(
        at.wstring(), usvfs::RedirectionDataLocal(narrow(target)));
    const auto read = [&](HANDLE h) {
      std::string text(64, '\0');
      DWORD got = 0;
      ::ReadFile(h, text.data(), 64, &got, nullptr);
      text.resize(got);
      usvfs::hook_NtClose(h);
      return text;
    };
    // NtOpenFile
    HANDLE h = hooked_NtOpenFile(at.c_str(), GENERIC_READ | SYNCHRONIZE,
                                 FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
    EXPECT_NE(INVALID_HANDLE_VALUE, h) << narrow(target);
    if (h != INVALID_HANDLE_VALUE) {
      EXPECT_EQ("the real one", read(h));
    }
    // NtCreateFile
    const std::wstring nt = L"\\??\\" + at.wstring();
    UNICODE_STRING string{static_cast<USHORT>(nt.size() * 2),
                          static_cast<USHORT>(nt.size() * 2),
                          const_cast<PWSTR>(nt.c_str())};
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length     = sizeof(attributes);
    attributes.ObjectName = &string;
    IO_STATUS_BLOCK status{};
    HANDLE created = INVALID_HANDLE_VALUE;
    const NTSTATUS res = usvfs::hook_NtCreateFile(
        &created, GENERIC_READ | SYNCHRONIZE, &attributes, &status, nullptr,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
        1,  // FILE_OPEN
        FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
    EXPECT_EQ(STATUS_SUCCESS, res) << std::hex << res << " " << narrow(target);
    if (res == STATUS_SUCCESS) {
      EXPECT_EQ("the real one", read(created));
    }
  }
  context.reset();
  sfs::remove_all(folder, ec);
  if (!shared) {
    GTEST_SKIP() << "this drive has no administrative share here";
  }
}

namespace
{
// kernelbase's NtClose, as usvfs hooks it in a program
NTSTATUS WINAPI closeThroughTheHook(HANDLE handle)
{
  return usvfs::hook_NtClose(handle);
}
}  // namespace

// a thread that ran a hook and exits leaves no handle behind (usvfs issue 100, up to
// ~1,000 handles a second in a program that starts many threads): the Boost thread
// data of the hooks' per-thread state, freed at the thread's exit by a CloseHandle that
// went through the hooked NtClose, was made again there, with an event nobody closed
TEST_F(USVFSTest, ExitedThreadsLeaveNoHandles)
{
  ImportHook hook(::GetModuleHandleW(L"kernelbase.dll"), "NtClose",
                  reinterpret_cast<void*>(&closeThroughTheHook));
  ASSERT_TRUE(hook.placed());
  constexpr int Threads = 200;
  DWORD before = 0;
  ::GetProcessHandleCount(::GetCurrentProcess(), &before);
  for (int i = 0; i < Threads; ++i) {
    std::thread([] {
      // any hook: it keeps the thread's hook groups
      usvfs::hook_NtClose(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    }).join();
  }
  DWORD after = 0;
  ::GetProcessHandleCount(::GetCurrentProcess(), &after);
  EXPECT_LT(after, before + Threads / 2) << before << " -> " << after;
}

// a path given with the 8.3 short name of a real folder (C:\PROGRA~2 for C:\Program
// Files (x86)) finds what is mapped below it: the tree has the long names, and the
// lookup missed (usvfs issue 105: programs built with Nuitka, which load their modules
// through their folder's short name, didn't start)
TEST_F(USVFSTest, AShortNameInThePathFindsTheMappedFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder game(L"usvfs short name game");
  ScratchFolder mod(L"usvfs_short_name_mod");
  const sfs::path data = game.path / L"A Long Folder Name";
  sfs::create_directories(data);
  std::ofstream(mod.path / L"real.txt", std::ios::binary) << "the mod's";
  std::ofstream(data / L"own.txt", std::ios::binary) << "the folder's";
  wchar_t shortName[MAX_PATH] = {};
  const DWORD n = ::GetShortPathNameW(data.c_str(), shortName, MAX_PATH);
  const std::wstring shortData(shortName, n);
  if (n == 0 || n >= MAX_PATH || shortData.find(L'~') == std::wstring::npos) {
    GTEST_SKIP() << "no 8.3 names on this drive";
  }
  context->redirectionTable().addFile(
      (data / L"virtual.txt").wstring(),
      usvfs::RedirectionDataLocal(narrow((mod.path / L"real.txt").wstring())));
  const auto read = [&](HANDLE h) {
    std::string text(64, '\0');
    DWORD got = 0;
    ::ReadFile(h, text.data(), 64, &got, nullptr);
    text.resize(got);
    usvfs::hook_NtClose(h);
    return text;
  };

  // the open of ntdll
  const std::wstring virtualFile = shortData + L"\\virtual.txt";
  HANDLE h = hooked_NtOpenFile(virtualFile.c_str(), GENERIC_READ | SYNCHRONIZE,
                               FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_EQ("the mod's", read(h));
  // the create (CreateFileW and the like)
  const std::wstring nt = L"\\??\\" + virtualFile;
  UNICODE_STRING string{static_cast<USHORT>(nt.size() * 2),
                        static_cast<USHORT>(nt.size() * 2), const_cast<PWSTR>(nt.c_str())};
  OBJECT_ATTRIBUTES attributes{};
  attributes.Length     = sizeof(attributes);
  attributes.ObjectName = &string;
  IO_STATUS_BLOCK status{};
  HANDLE created     = INVALID_HANDLE_VALUE;
  const NTSTATUS res = usvfs::hook_NtCreateFile(
      &created, GENERIC_READ | SYNCHRONIZE, &attributes, &status, nullptr,
      FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
      1,  // FILE_OPEN
      FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
  ASSERT_EQ(STATUS_SUCCESS, res) << std::hex << res;
  EXPECT_EQ("the mod's", read(created));
  // kernel32's
  EXPECT_NE(INVALID_FILE_ATTRIBUTES, usvfs::hook_GetFileAttributesW(virtualFile.c_str()));

  // a listing of the folder by its short name has the mapped file next to its own
  {
    HANDLE dir = hooked_NtOpenFile(shortData.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    ASSERT_NE(INVALID_HANDLE_VALUE, dir);
    std::set<std::wstring> names;
    alignas(8) char buffer[16384];
    IO_STATUS_BLOCK listed{};
    while (usvfs::hook_NtQueryDirectoryFile(dir, nullptr, nullptr, nullptr, &listed, buffer,
                                            sizeof(buffer), FileDirectoryInformation, FALSE,
                                            nullptr, FALSE) == STATUS_SUCCESS) {
      for (auto* info = reinterpret_cast<FILE_DIRECTORY_INFORMATION*>(buffer);;
           info = reinterpret_cast<FILE_DIRECTORY_INFORMATION*>(
               reinterpret_cast<char*>(info) + info->NextEntryOffset)) {
        names.insert(std::wstring(info->FileName, info->FileNameLength / sizeof(wchar_t)));
        if (info->NextEntryOffset == 0) {
          break;
        }
      }
    }
    usvfs::hook_NtClose(dir);
    EXPECT_EQ(1u, names.count(L"own.txt"));
    EXPECT_EQ(1u, names.count(L"virtual.txt"));
  }

  // what isn't mapped is the real file, by either name
  h = hooked_NtOpenFile((shortData + L"\\own.txt").c_str(), GENERIC_READ | SYNCHRONIZE,
                        FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  EXPECT_EQ("the folder's", read(h));
  // and a short name of a folder that isn't there stays as it is
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((game.path / L"NOSUCH~1\\virtual.txt").c_str()));
  // as does a long name with a ~ in it
  sfs::create_directories(game.path / L"tilde~name");
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES,
            usvfs::hook_GetFileAttributesW((game.path / L"tilde~name\\virtual.txt").c_str()));
  context.reset();
}

// the tree moves to a bigger shared memory block while a move is under way: what the
// hook kept of the old block is not touched again
TEST_F(USVFSTest, TheTreeGrowsInTheMiddleOfAMove)
{
  auto params = defaultUsvfsParams();
  ScratchFolder folder(L"usvfs_grow_test");
  const sfs::path real = folder.path / L"real";
  const sfs::path seen = folder.path / L"seen";
  sfs::create_directories(real);

  // fills the tree with files until it moves to a bigger block or has `most` of them
  const auto fill = [&](usvfs::HookContext& context, int most) {
    auto& tree = context.redirectionTable();
    tree.addDirectory(seen.wstring(),
                      usvfs::RedirectionDataLocal(narrow(real.wstring()) + "\\"),
                      ush::FLAG_DIRECTORY | ush::FLAG_CREATETARGET);
    const std::string block = tree.shmName();
    int added               = 0;
    for (; added < most && tree.shmName() == block; ++added) {
      const std::wstring name = L"f" + std::to_wstring(100000 + added) +
                                std::wstring(90, L'n');
      tree.addFile((seen / name).wstring(),
                   usvfs::RedirectionDataLocal(narrow((real / name).wstring())));
    }
    return added;
  };

  int room = 0;
  {
    std::unique_ptr<usvfs::HookContext> context(
        usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
    room = fill(*context, 100000);
  }
  ASSERT_LT(200, room);
  ASSERT_GT(100000, room);

  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ASSERT_EQ(room - 100, fill(*context, room - 100));
  const std::string block = context->redirectionTable().shmName();
  bool grown              = false;
  int moves               = 0;
  for (; !grown && moves < 1000; ++moves) {
    writeSized(real / L"new.tmp", 1);
    context->redirectionTable().addFile(
        (seen / L"new.tmp").wstring(),
        usvfs::RedirectionDataLocal(narrow((real / L"new.tmp").wstring())));
    // only what the move itself adds counts
    const bool before       = context->redirectionTable().shmName() == block;
    const std::wstring name = std::to_wstring(moves) + std::wstring(90, L'n');
    ASSERT_TRUE(
        usvfs::hook_MoveFileW((seen / L"new.tmp").c_str(), (seen / name).c_str()));
    ASSERT_NE(nullptr,
              context->redirectionTable()->findNode((seen / name).wstring()).get());
    ASSERT_EQ(nullptr, context->redirectionTable()
                           ->findNode((seen / L"new.tmp").wstring())
                           .get());
    grown = before && context->redirectionTable().shmName() != block;
    ASSERT_TRUE(before) << "it grew before the move";
  }
  EXPECT_TRUE(grown) << moves;
}

// paths of more than MAX_PATH characters: the ones a program gives with \\?\ and the
// ones only a mod has
TEST_F(USVFSTest, LongPathsThroughTheWin32Functions)
{
  if (underWine()) {
    GTEST_SKIP() << "Wine takes long paths without the prefix";
  }
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder folder(L"usvfs_longpath_test");
  const auto prefixed = [](const sfs::path& p) {
    return LR"(\\?\)" + p.wstring();
  };
  const auto put = [&](const sfs::path& p) {
    HANDLE h = ::CreateFileW(prefixed(p).c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, 0, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    ::CloseHandle(h);
  };
  const auto exists = [&](const sfs::path& p) {
    return ::GetFileAttributesW(prefixed(p).c_str()) != INVALID_FILE_ATTRIBUTES;
  };
  sfs::path deep = folder.path;
  for (wchar_t c : {L'a', L'b'}) {
    deep /= std::wstring(140, c);
    ASSERT_TRUE(::CreateDirectoryW(prefixed(deep).c_str(), nullptr));
  }

  // not mapped, asked for with the prefix
  put(deep / L"own.txt");
  const std::wstring own = prefixed(deep / L"own.txt");
  WIN32_FILE_ATTRIBUTE_DATA data{};
  WIN32_FIND_DATAW found{};
  EXPECT_NE(INVALID_FILE_ATTRIBUTES, usvfs::hook_GetFileAttributesW(own.c_str()));
  EXPECT_TRUE(
      usvfs::hook_GetFileAttributesExW(own.c_str(), GetFileExInfoStandard, &data));
  HANDLE search = usvfs::hook_FindFirstFileExW(own.c_str(), FindExInfoStandard, &found,
                                               FindExSearchNameMatch, nullptr, 0);
  EXPECT_NE(INVALID_HANDLE_VALUE, search);
  ::FindClose(search);
  EXPECT_STREQ(L"own.txt", found.cFileName);
  EXPECT_TRUE(usvfs::hook_DeleteFileW(own.c_str()));
  EXPECT_FALSE(exists(deep / L"own.txt"));

  // a name that only exists with the prefix: not its neighbour without the dot
  put(folder.path / L"dot");
  put(folder.path / L"dot.");
  EXPECT_TRUE(usvfs::hook_DeleteFileW(prefixed(folder.path / L"dot.").c_str()));
  EXPECT_TRUE(exists(folder.path / L"dot"));

  // a short path mapped to a long one
  const sfs::path seen = folder.path / L"seen";
  const auto map = [&](const wchar_t* name) {
    put(deep / name);
    context->redirectionTable().addFile(
        (seen / name).wstring(),
        usvfs::RedirectionDataLocal(narrow((deep / name).wstring())));
  };
  map(L"mod.txt");
  const std::wstring mod = (seen / L"mod.txt").wstring();
  EXPECT_NE(INVALID_FILE_ATTRIBUTES, usvfs::hook_GetFileAttributesW(mod.c_str()));
  EXPECT_TRUE(
      usvfs::hook_GetFileAttributesExW(mod.c_str(), GetFileExInfoStandard, &data));
  EXPECT_TRUE(usvfs::hook_SetFileAttributesW(mod.c_str(), FILE_ATTRIBUTE_ARCHIVE));
  EXPECT_TRUE(usvfs::hook_CopyFileExW(mod.c_str(), (folder.path / L"copy.txt").c_str(),
                                      nullptr, nullptr, nullptr, 0));
  EXPECT_TRUE(exists(folder.path / L"copy.txt"));
  EXPECT_TRUE(usvfs::hook_DeleteFileW(mod.c_str()));
  EXPECT_FALSE(exists(deep / L"mod.txt"));
  map(L"one.txt");
  EXPECT_TRUE(usvfs::hook_MoveFileW((seen / L"one.txt").c_str(),
                                    (folder.path / L"one.txt").c_str()));
  EXPECT_TRUE(exists(folder.path / L"one.txt"));
  map(L"two.txt");
  EXPECT_TRUE(usvfs::hook_MoveFileExW((seen / L"two.txt").c_str(),
                                      (folder.path / L"two.txt").c_str(), 0));
  map(L"three.txt");
  EXPECT_TRUE(usvfs::hook_MoveFileWithProgressW((seen / L"three.txt").c_str(),
                                                (folder.path / L"three.txt").c_str(),
                                                nullptr, nullptr, 0));

  // a mapped folder, searched
  context->redirectionTable().addDirectory(
      (folder.path / L"dir").wstring(),
      usvfs::RedirectionDataLocal(narrow(deep.wstring()) + "\\"),
      ush::FLAG_DIRECTORY);
  put(deep / L"inside.txt");
  search = usvfs::hook_FindFirstFileExW((folder.path / L"dir" / L"ins*").c_str(),
                                        FindExInfoStandard, &found,
                                        FindExSearchNameMatch, nullptr, 0);
  EXPECT_NE(INVALID_HANDLE_VALUE, search);
  ::FindClose(search);
  EXPECT_STREQ(L"inside.txt", found.cFileName);

  // ends with a slash: an error of its own, not the last one there was
  ::SetLastError(ERROR_SUCCESS);
  EXPECT_EQ(INVALID_HANDLE_VALUE,
            usvfs::hook_FindFirstFileExW((folder.path.wstring() + L"\\").c_str(),
                                         FindExInfoStandard, &found,
                                         FindExSearchNameMatch, nullptr, 0));
  EXPECT_EQ(static_cast<DWORD>(ERROR_FILE_NOT_FOUND), ::GetLastError());

  // how a path is given to Windows
  const std::wstring tail(300, L'x');
  EXPECT_EQ(LR"(\\?\UNC\server\share\)" + tail,
            static_cast<LPCWSTR>(
                usvfs::CallPath((LR"(\\server\share\)" + tail).c_str(), true)));
  for (const std::wstring& asIs :
       {LR"(\\?\C:\)" + tail, LR"(\\.\)" + tail, LR"(sub\)" + tail, std::wstring(L"C:\\a")}) {
    EXPECT_EQ(asIs, static_cast<LPCWSTR>(usvfs::CallPath(asIs.c_str(), true)));
  }
  EXPECT_EQ(nullptr, static_cast<LPCWSTR>(usvfs::CallPath(nullptr, true)));

  std::error_code ec;
  sfs::remove_all(prefixed(folder.path), ec);
}

// an INI of a mod or profile whose folder is named with characters that the program's
// code page lacks, read and written through the ANSI functions
TEST_F(USVFSTest, AnsiProfileFunctionsWithAFolderInAnotherScript)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder folder(L"usvfs_ansi_test");
  // Cyrillic, Japanese and Hebrew: no code page but UTF-8 has them all
  const sfs::path real = folder.path / L"\x041f\x65e5\x05d0";
  sfs::create_directories(real);
  std::ofstream(real / L"game.ini", std::ios::binary)
      << "[Display]\r\nwidth=1920\r\nheight=1080\r\n[Empty]\r\n";
  const std::string seen = (folder.path / L"game.ini").string();
  context->redirectionTable().addFile(
      (folder.path / L"game.ini").wstring(),
      usvfs::RedirectionDataLocal(narrow((real / L"game.ini").wstring())));

  char text[64] = {};
  EXPECT_EQ(4u, usvfs::hook_GetPrivateProfileStringA("Display", "width", "none", text,
                                                     sizeof(text), seen.c_str()));
  EXPECT_STREQ("1920", text);
  EXPECT_EQ(4u, usvfs::hook_GetPrivateProfileStringA("Display", "depth", "none", text,
                                                     sizeof(text), seen.c_str()));
  EXPECT_STREQ("none", text);
  // cut to the buffer
  EXPECT_EQ(2u, usvfs::hook_GetPrivateProfileStringA("Display", "width", "none", text, 3,
                                                     seen.c_str()));
  EXPECT_STREQ("19", text);
  EXPECT_EQ(0u, usvfs::hook_GetPrivateProfileStringA("Display", "width", "none", text, 0,
                                                     seen.c_str()));
  // lists: the keys of a section, the sections, a section
  EXPECT_EQ(13u, usvfs::hook_GetPrivateProfileStringA("Display", nullptr, nullptr, text,
                                                      sizeof(text), seen.c_str()));
  EXPECT_EQ(std::string("width\0height\0\0", 14), std::string(text, 14));
  EXPECT_EQ(14u, usvfs::hook_GetPrivateProfileStringA(nullptr, nullptr, nullptr, text,
                                                      sizeof(text), seen.c_str()));
  EXPECT_EQ(std::string("Display\0Empty\0\0", 15), std::string(text, 15));
  EXPECT_EQ(23u, usvfs::hook_GetPrivateProfileSectionA("Display", text, sizeof(text),
                                                       seen.c_str()));
  EXPECT_EQ(std::string("width=1920\0height=1080\0\0", 24), std::string(text, 24));
  EXPECT_EQ(6u, usvfs::hook_GetPrivateProfileSectionA("Display", text, 8, seen.c_str()));
  EXPECT_EQ(std::string("width=\0\0", 8), std::string(text, 8));
  // written where the mod is
  EXPECT_TRUE(
      usvfs::hook_WritePrivateProfileStringA("Display", "width", "2560", seen.c_str()));
  EXPECT_TRUE(
      usvfs::hook_WritePrivateProfileStringA("Display", "height", nullptr, seen.c_str()));
  wchar_t wide[16] = {};
  ::GetPrivateProfileStringW(L"Display", L"width", L"", wide, 16,
                             (real / L"game.ini").c_str());
  EXPECT_STREQ(L"2560", wide);
  ::GetPrivateProfileStringW(L"Display", L"height", L"gone", wide, 16,
                             (real / L"game.ini").c_str());
  EXPECT_STREQ(L"gone", wide);
}

// the second end of a pipe whose first end has the handle value of a file that was
// closed where no hook saw it
TEST_F(USVFSTest, PipeWithTheHandleOfAClosedFile)
{
  auto params = defaultUsvfsParams();
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  ScratchFolder folder(L"usvfs_pipe_test");
  std::ofstream((folder.path / L"old.txt").string()) << "old";
  // closed with a plain CloseHandle; the values come back to the next handles made
  std::vector<HANDLE> closed;
  for (int i = 0; i < 64; ++i) {
    HANDLE file = hooked_NtOpenFile((folder.path / L"old.txt").c_str(),
                                    GENERIC_READ | SYNCHRONIZE, FILE_SHARE_READ,
                                    FILE_SYNCHRONOUS_IO_NONALERT);
    ASSERT_NE(INVALID_HANDLE_VALUE, file);
    closed.push_back(file);
  }
  for (HANDLE file : closed) {
    ::CloseHandle(file);
  }
  HANDLE pipe = INVALID_HANDLE_VALUE;
  std::vector<HANDLE> others;
  for (int i = 0; i < 200 && pipe == INVALID_HANDLE_VALUE; ++i) {
    HANDLE end = ::CreateNamedPipeW(
        (L"\\\\.\\pipe\\usvfs_pipe_test_" + std::to_wstring(::GetCurrentProcessId()) +
         L"_" + std::to_wstring(i))
            .c_str(),
        PIPE_ACCESS_INBOUND, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, end);
    if (std::find(closed.begin(), closed.end(), end) != closed.end()) {
      pipe = end;
    } else {
      others.push_back(end);
    }
  }
  ASSERT_NE(INVALID_HANDLE_VALUE, pipe) << "the value never came back";

  UNICODE_STRING none{};
  OBJECT_ATTRIBUTES attributes{};
  attributes.Length        = sizeof(attributes);
  attributes.RootDirectory = pipe;
  attributes.ObjectName    = &none;
  IO_STATUS_BLOCK status{};
  HANDLE other = nullptr;
  EXPECT_GE(usvfs::hook_NtOpenFile(&other, GENERIC_WRITE | SYNCHRONIZE, &attributes,
                                   &status, FILE_SHARE_READ,
                                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE),
            0);
  EXPECT_EQ(static_cast<DWORD>(FILE_TYPE_PIPE), ::GetFileType(other));
  DWORD written = 0, read = 0;
  char text[4]  = {};
  EXPECT_TRUE(::WriteFile(other, "abc", 3, &written, nullptr));
  EXPECT_TRUE(::ReadFile(pipe, text, 3, &read, nullptr));
  EXPECT_STREQ("abc", text);
  ::CloseHandle(other);
  ::CloseHandle(pipe);
  for (HANDLE h : others) {
    ::CloseHandle(h);
  }
}

namespace
{
// this process taken for a 32-bit one on 64-bit Windows, and the one it injects into
// for a 64-bit one
BOOL WINAPI askedBy32Bit(HANDLE process, PBOOL wow64)
{
  *wow64 = process == ::GetCurrentProcess();
  return TRUE;
}

DWORD WINAPI proxyWaitFails(HANDLE handle, DWORD milliseconds)
{
  if (milliseconds == 15000) {
    return WAIT_FAILED;
  }
  return ::WaitForSingleObjectEx(handle, milliseconds, FALSE);
}
}  // namespace

TEST_F(USVFSTest, InjectingThroughAMissingLibraryOrProxy)
{
  auto params = defaultUsvfsParams();
  ScratchFolder folder(L"usvfs_inject_test");
  sfs::create_directories(folder.path / L"bin");
  HANDLE self = nullptr;
  ASSERT_TRUE(::DuplicateHandle(::GetCurrentProcess(), ::GetCurrentProcess(),
                                ::GetCurrentProcess(), &self, 0, FALSE,
                                DUPLICATE_SAME_ACCESS));
  const auto inject = [&] {
    usvfs::injectProcess((folder.path / L"bin").wstring(), *params, self,
                         ::GetCurrentThread());
  };
  // the same bitness: no library in bin, nor in the lib folder beside it
  EXPECT_THROW(inject(), std::exception);

  // another bitness: the proxy does it
  ImportHook bitness(::GetModuleHandleW(nullptr), "IsWow64Process", &askedBy32Bit);
  ASSERT_TRUE(bitness.placed());
  EXPECT_THROW(inject(), std::exception);  // no proxy
  const sfs::path proxy = folder.path / L"bin" / OtherProxy;
  // (a folder of that name: a file that is no program could make Windows ask)
  sfs::create_directory(proxy);
  EXPECT_THROW(inject(), std::exception);  // it can't be started
  sfs::remove(proxy);
  // this program stands in for it (see main()); the copy finds the libraries beside
  // the original (a coverage build adds one)
  wchar_t program[MAX_PATH];
  GetModuleFileNameW(nullptr, program, MAX_PATH);
  std::wstring path(32767, L'\0');
  path.resize(::GetEnvironmentVariableW(L"PATH", path.data(),
                                        static_cast<DWORD>(path.size())));
  ::SetEnvironmentVariableW(
      L"PATH",
      (sfs::path(program).parent_path().wstring() + L";" + path).c_str());
  sfs::copy_file(program, proxy, sfs::copy_options::overwrite_existing);
  // what the injection logs, from here on
  std::ostringstream log;
  auto sink        = std::make_shared<spdlog::sinks::ostream_sink_mt>(log);
  auto usvfsLog    = spdlog::get("usvfs");
  const auto level = usvfsLog->level();
  usvfsLog->sinks().push_back(sink);
  usvfsLog->set_level(spdlog::level::debug);
  EXPECT_NO_THROW(inject());
  EXPECT_EQ(std::string::npos, log.str().find("[error]")) << log.str();
  // a proxy that fails leaves the program without the virtual file system: the start
  // goes on as before, and the log says so
  ::SetEnvironmentVariableW(L"USVFS_TEST_PROXY_EXIT_CODE", L"3");
  EXPECT_NO_THROW(inject());
  ::SetEnvironmentVariableW(L"USVFS_TEST_PROXY_EXIT_CODE", nullptr);
  EXPECT_NE(std::string::npos, log.str().find("[error]")) << log.str();
  EXPECT_NE(std::string::npos, log.str().find("failed with exit code 3")) << log.str();
  usvfsLog->sinks().pop_back();
  usvfsLog->set_level(level);
  // one that doesn't end in time is ended, and one that can't be waited for too
  ::SetEnvironmentVariableW(L"USVFS_TEST_PROXY_SLEEPS", L"1");
  EXPECT_THROW(inject(), std::exception);
  {
    ImportHook wait(::GetModuleHandleW(nullptr), "WaitForSingleObject",
                    &proxyWaitFails);
    ASSERT_TRUE(wait.placed());
    EXPECT_THROW(inject(), std::exception);
  }
  ::SetEnvironmentVariableW(L"USVFS_TEST_PROXY_SLEEPS", nullptr);
  ::SetEnvironmentVariableW(L"PATH", path.c_str());
  ::CloseHandle(self);
  // the copies end and let their file go
  for (int i = 0; i < 100 && sfs::exists(proxy); ++i) {
    std::error_code ec;
    sfs::remove(proxy, ec);
    ::Sleep(50);
  }
  EXPECT_FALSE(sfs::exists(proxy));
}

TEST_F(USVFSTest, ASecondHookContextIsRefused)
{
  auto params = defaultUsvfsParams("usvfs_test_second");
  std::unique_ptr<usvfs::HookContext> first(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  EXPECT_THROW(usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)),
               std::runtime_error);
  // the first goes on working
  first->redirectionTable().addFile(std::string("C:\\still\\here.txt"),
                                    usvfs::RedirectionDataLocal("C:\\there.txt"));
  EXPECT_NE(nullptr, first->redirectionTable()->findNodeUtf8("C:\\still\\here.txt")
                         .get());
}

// the export controllers built against the old parameters call
extern "C" __declspec(dllimport) usvfs::HookContext* __cdecl CreateHookContext(
    const USVFSParameters& oldParams, HMODULE module);

TEST_F(USVFSTest, TheOldParametersMakeAHookContext)
{
  USVFSParameters old{};
  strcpy_s(old.instanceName, "usvfs_test_old");
  strcpy_s(old.currentSHMName, "usvfs_test_old");
  strcpy_s(old.currentInverseSHMName, "inv_usvfs_test_old");
  old.debugMode      = true;
  old.logLevel       = LogLevel::Debug;
  old.crashDumpsType = CrashDumpsType::None;
  std::unique_ptr<usvfs::HookContext> context(
      CreateHookContext(old, ::GetModuleHandle(nullptr)));
  ASSERT_NE(nullptr, context.get());
  usvfs::shared::SharedMemoryT memory(boost::interprocess::open_only,
                                      "usvfs_test_old");
  auto* shared = memory.find<usvfs::SharedParameters>("parameters").first;
  ASSERT_NE(nullptr, shared);
  EXPECT_EQ("usvfs_test_old", shared->instanceName());
  EXPECT_EQ("inv_usvfs_test_old", shared->currentInverseSHMName());
}

TEST_F(USVFSTest, ATreeWhoseNameAnotherObjectHasCannotBeMade)
{
  HANDLE taken = ::CreateMutexW(nullptr, FALSE, L"usvfs_taken_tree_1");
  ASSERT_NE(nullptr, taken);
  EXPECT_THROW(usvfs::RedirectionTreeContainer("usvfs_taken_tree", 64 * 1024),
               std::exception);
  ::CloseHandle(taken);
  EXPECT_NO_THROW(
      usvfs::RedirectionTreeContainer("usvfs_taken_tree", 64 * 1024));
}

TEST(DosPattern, MatchesAsTheSystemDoes)
{
  // FindFirstFile hands patterns over with DOS wildcards: ?lain.txt as >LAIN.TXT,
  // PLAIN.* as PLAIN"*, *.TXT as <.TXT
  const wchar_t* patterns[] = {
      L"*",        L"*.*",       L"*.TXT",     L"<.TXT",     L"PLAIN.*",  L"PLAIN\"*",
      L"?LAIN.TXT", L">LAIN.TXT", L"PLAIN.T?T", L"PLAIN.T>T", L"PLAIN\"T?T", L"<",
      L"<.",       L"*.",        L"<.<",       L"A>>>",      L"A>>>.>>>", L"A???",
      L"A\"",      L"A\"*",      L"A<",        L"<A",        L"A*B",      L"A<B",
      L"\"*",      L">",         L">>",        L"*\"",       L"<\"",      L"PLAIN.TXT",
      L"A.B.<",    L"A.<.C",     L"<.C",       L"A>.C",      L"A\"B",     L"A\"\"B",
      L"<<",       L"<*",        L"*<",        L">.>",       L"A.>",      L"A>\"",
      L"<\"<",     L"?",         L"??",        L"*.?"};
  const wchar_t* names[] = {L"PLAIN.TXT", L"PLAIN",  L"A",       L"AB",      L"ABC",
                            L"A.B",       L"A.B.C",  L"A.",      L".A",      L"ABCD",
                            L"ABCDE.FGH", L"X.TXT",  L"PLAIN.T", L"A.B.C.D", L"AXB",
                            L"A.C",       L"AB.C",   L"..",      L".",
                            L"A.B.",      L"AB.",    L"...",     L"A..B",    L"A.BC.D"};
  using IsNameInExpression =
      BOOLEAN(NTAPI*)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN, PWCH);
  const auto system = reinterpret_cast<IsNameInExpression>(
      ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "RtlIsNameInExpression"));
  if (system == nullptr) {
    // Wine 10: a few results Windows gives, checked by hand
    EXPECT_TRUE(usvfs::dirlisting::matchesDosPattern(L">LAIN.TXT", L"PLAIN.TXT"));
    EXPECT_TRUE(usvfs::dirlisting::matchesDosPattern(L"PLAIN\"*", L"PLAIN.TXT"));
    EXPECT_TRUE(usvfs::dirlisting::matchesDosPattern(L"PLAIN\"*", L"PLAIN"));
    EXPECT_TRUE(usvfs::dirlisting::matchesDosPattern(L"<.TXT", L"A.B.TXT"));
    EXPECT_FALSE(usvfs::dirlisting::matchesDosPattern(L"<.TXT", L"A.TXT.B"));
    EXPECT_FALSE(usvfs::dirlisting::matchesDosPattern(L"A>>>", L"ABCDE"));
    return;
  }
  for (const wchar_t* pattern : patterns) {
    for (const wchar_t* name : names) {
      UNICODE_STRING expression{
          static_cast<USHORT>(wcslen(pattern) * 2), static_cast<USHORT>(wcslen(pattern) * 2),
          const_cast<PWSTR>(pattern)};
      UNICODE_STRING candidate{static_cast<USHORT>(wcslen(name) * 2),
                               static_cast<USHORT>(wcslen(name) * 2),
                               const_cast<PWSTR>(name)};
      const bool expected = system(&expression, &candidate, FALSE, nullptr) != FALSE;
      EXPECT_EQ(expected, usvfs::dirlisting::matchesDosPattern(pattern, name))
          << ::testing::PrintToString(std::wstring(pattern)) << " / "
          << ::testing::PrintToString(std::wstring(name));
    }
  }
}

TEST(ObjectName, ASubstDriveIsNamedByTheFolderItStandsFor)
{
  // the device name of a real folder, as NtQueryObject gives it
  const auto deviceName = [](const std::wstring& folder) {
    HANDLE hdl = ::CreateFileW(folder.c_str(), GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    EXPECT_NE(INVALID_HANDLE_VALUE, hdl);
    char buffer[2048];
    EXPECT_EQ(STATUS_SUCCESS,
              ::NtQueryObject(hdl, ObjectNameInformation, buffer, sizeof(buffer), nullptr));
    ::CloseHandle(hdl);
    const auto* info = reinterpret_cast<OBJECT_NAME_INFORMATION*>(buffer);
    return std::wstring(info->Name.Buffer, info->Name.Length / sizeof(wchar_t));
  };

  ScratchFolder folder(L"usvfs_subst_test");
  const std::wstring real = folder.path.wstring();

  // a free drive letter for the test's own subst drive
  wchar_t drive[] = L"?:";
  for (wchar_t letter = L'Z'; letter >= L'M' && drive[0] == L'?'; --letter) {
    if ((::GetLogicalDrives() & (1u << (letter - L'A'))) == 0) {
      drive[0] = letter;
    }
  }
  ASSERT_NE(L'?', drive[0]);
  ASSERT_TRUE(::DefineDosDeviceW(0, drive, real.c_str()));
  const std::wstring inside = deviceName(real) + L"\\np.exe";
  const std::wstring named =
      usvfs::objectNameOf(std::wstring(LR"(\??\)") + drive + L"\\np.exe");
  ::DefineDosDeviceW(DDD_REMOVE_DEFINITION, drive, real.c_str());
  expectSameName(inside, named);

  // a drive defined straight with the \??\ path, ending in a separator
  const std::wstring raw = LR"(\??\)" + real + L"\\";
  const DWORD rawFlags   = DDD_RAW_TARGET_PATH;
  ASSERT_TRUE(::DefineDosDeviceW(rawFlags, drive, raw.c_str()));
  const std::wstring rawNamed =
      usvfs::objectNameOf(std::wstring(LR"(\??\)") + drive + L"\\np.exe");
  ::DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_RAW_TARGET_PATH |
                         DDD_EXACT_MATCH_ON_REMOVE,
                     drive, raw.c_str());
  expectSameName(inside, rawNamed);

  // a plain drive is its device; what is not a drive path stays as it is
  expectSameName(deviceName(L"C:\\Windows") + L"\\notepad.exe",
                 usvfs::objectNameOf(LR"(\??\C:\Windows\notepad.exe)"));
  EXPECT_EQ(LR"(\??\UNC\server\share\a.txt)",
            usvfs::objectNameOf(LR"(\??\UNC\server\share\a.txt)"));
}

TEST_F(USVFSTestAuto, AProcessThatIsGoneIsNotListed)
{
  usvfs::shared::SharedMemoryT memory(boost::interprocess::open_only, "usvfs_test");
  auto* shared = memory.find<usvfs::SharedParameters>("parameters").first;
  ASSERT_NE(nullptr, shared);
  const DWORD gone = 0xfffffff0;  // no process has this id
  shared->registerProcess(gone);
  shared->registerProcess(::GetCurrentProcessId());
  size_t count = 16;
  DWORD pids[16]{};
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, pids));
  EXPECT_EQ(1u, count);
  EXPECT_EQ(::GetCurrentProcessId(), pids[0]);
  shared->unregisterProcess(gone);

  // a process that ended while something still holds its handle: the id opens, but
  // the process has an exit code
  wchar_t command[] = L"cmd.exe /c exit 3";
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  ASSERT_TRUE(::CreateProcessW(nullptr, command, nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
  ::CloseHandle(pi.hThread);
  EXPECT_EQ(WAIT_OBJECT_0, ::WaitForSingleObject(pi.hProcess, 10000));
  shared->registerProcess(pi.dwProcessId);
  count = 16;
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, pids));
  EXPECT_EQ(1u, count);
  shared->unregisterProcess(pi.dwProcessId);
  ::CloseHandle(pi.hProcess);

  shared->unregisterProcess(::GetCurrentProcessId());
}

TEST_F(USVFSTestAuto, AProcessIdGivenAgainToAnotherProgramIsNotListed)
{
  usvfs::shared::SharedMemoryT memory(boost::interprocess::open_only, "usvfs_test");
  auto* shared = memory.find<usvfs::SharedParameters>("parameters").first;
  ASSERT_NE(nullptr, shared);
  const DWORD self = ::GetCurrentProcessId();
  size_t count     = 16;
  DWORD pids[16]{};

  // registered with another start than this process had: the program that was
  // registered under this id ended, and the id now belongs to this one
  shared->registerProcess(self, 1);
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, pids));
  EXPECT_EQ(0u, count);
  DWORD* list = nullptr;
  EXPECT_TRUE(usvfsGetVFSProcessList2(&count, &list));
  EXPECT_EQ(0u, count);
  std::free(list);

  // with its own start it is listed
  FILETIME created{}, exited{}, kernel{}, user{};
  ASSERT_TRUE(::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user));
  shared->registerProcess(
      self, (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime);
  count = 16;
  EXPECT_TRUE(usvfsGetVFSProcessList(&count, pids));
  ASSERT_EQ(1u, count);
  EXPECT_EQ(self, pids[0]);
  ASSERT_EQ(1u, shared->registeredProcessStarts().size());
  EXPECT_NE(0u, shared->registeredProcessStarts()[0].started);

  // unregistering drops the start with the id
  shared->unregisterProcess(self);
  shared->registerProcess(self);
  ASSERT_EQ(1u, shared->registeredProcessStarts().size());
  EXPECT_EQ(0u, shared->registeredProcessStarts()[0].started);
  // the list upstream 2.5.2 exports, with the ids alone
  ASSERT_EQ(1u, shared->registeredProcesses().size());
  EXPECT_EQ(self, shared->registeredProcesses()[0]);
  shared->unregisterProcess(self);
}

TEST(MiniDump, AFolderThatTakesNoFileGivesNoDump)
{
  if (underWine()) {
    GTEST_SKIP() << "the folder rights the test sets are not enforced the same in Wine";
  }
  ScratchFolder folder(L"usvfs_dump_test");
  const auto rights = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    ASSERT_TRUE(::ConvertStringSecurityDescriptorToSecurityDescriptorW(
        sddl, SDDL_REVISION_1, &sd, nullptr));
    ASSERT_TRUE(::SetFileSecurityW(folder.path.c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  // no new file in it
  rights(L"D:P(D;;0x2;;;WD)(A;OICI;FA;;;WD)");
  EXPECT_EQ(6, usvfsCreateMiniDump(nullptr, CrashDumpsType::Mini,
                                   folder.path.c_str()));
  rights(L"D:P(A;OICI;FA;;;WD)");
  EXPECT_TRUE(sfs::is_empty(folder.path));
}

// ---------------------------------------------------------------------------------
// listings where RtlIsNameInExpression is missing (Wine): the patterns are matched
// by usvfs itself

namespace
{
decltype(&::GetProcAddress) g_realGetProcAddress = nullptr;

FARPROC WINAPI withoutNameMatching(HMODULE module, LPCSTR name)
{
  if (!IS_INTRESOURCE(name) && std::strcmp(name, "RtlIsNameInExpression") == 0) {
    return nullptr;
  }
  return g_realGetProcAddress(module, name);
}

// in a process of its own (the function is looked up once): exits with 0 when every
// pattern listed what it names
void listWithoutNameMatching()
{
  SHMLogger::create("usvfs");
  usvfsInitLogging();
  g_realGetProcAddress = &::GetProcAddress;
  const HMODULE dll    = ::GetModuleHandleW(OwnUsvfsDll);
  ImportHook hook(dll, "GetProcAddress", &withoutNameMatching);
  if (!hook.placed()) {
    std::exit(2);
  }
  g_realGetProcAddress = hook.real<decltype(&::GetProcAddress)>();
  ScratchFolder root(L"usvfs_byhand_test");
  const sfs::path disk = root.path / L"disk";
  writeSized(disk / L"a.txt", 1);
  writeSized(disk / L"ab.dat", 2);
  writeSized(root.path / L"mod" / L"Axe.TXT", 3);
  auto params = defaultUsvfsParams("usvfs_test_byhand");
  std::unique_ptr<usvfs::HookContext> context(
      usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));
  context->redirectionTable().addFile(
      (disk / L"Axe.TXT").wstring(),
      usvfs::RedirectionDataLocal(narrow((root.path / L"mod" / L"Axe.TXT").wstring())));
  const std::vector<std::pair<const wchar_t*, std::vector<std::wstring>>> cases = {
      {L"*.txt", {L"Axe.TXT", L"a.txt"}},
      {L"a?.dat", {L"ab.dat"}},
      {L"?.txt", {L"a.txt"}},
      {L"A*E*", {L"Axe.TXT"}},
      {L"a*z", {}},
      {L"a.txt?", {}}};
  int failed = 0;
  for (const auto& [pattern, expected] : cases) {
    HANDLE h = hooked_NtOpenFile(disk.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    std::vector<std::wstring> names;
    for (const auto& e : DirListingTest::listAll(h, 4096, false, pattern)) {
      names.push_back(e.name);
    }
    usvfs::hook_NtClose(h);
    std::sort(names.begin(), names.end());
    if (names != expected) {
      std::fwprintf(stderr, L"pattern %s listed %zu names\n", pattern, names.size());
      failed = 1;
    }
  }
  context.reset();
  std::exit(failed);
}
}  // namespace

TEST(DirListingByHand, PatternsAreMatchedWithoutTheSystemsFunction)
{
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  // that process ends by exit(), which leaves its folder: removed here
  ScratchFolder left(L"usvfs_byhand_test");
  EXPECT_EXIT(listWithoutNameMatching(), ::testing::ExitedWithCode(0), "");
}

// ---------------------------------------------------------------------------------
// a hooked program starts another that usvfs can't be injected into

// the export injection calls in the program it injects into
extern "C" __declspec(dllimport) void __cdecl InitHooks(LPVOID parameters, size_t size);

namespace
{
decltype(&::VirtualAllocEx) g_realVirtualAllocEx = nullptr;

LPVOID WINAPI noMemoryInOthers(HANDLE process, LPVOID address, SIZE_T size, DWORD type,
                               DWORD protection)
{
  if (process != ::GetCurrentProcess() &&
      ::GetProcessId(process) != ::GetCurrentProcessId()) {
    ::SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return nullptr;
  }
  return g_realVirtualAllocEx(process, address, size, type, protection);
}

// in a process of its own, hooked as an injected one is: the program it starts takes
// no memory for the library. Exits with 0 when it ran to its end all the same
void startWithoutInjection()
{
  auto params = defaultUsvfsParams("usvfs_test_noinject");
  usvfsSetDebugMode(params.get(), false);  // debug mode waits for a debugger
  InitHooks(params.get(), 0);
  g_realVirtualAllocEx = &::VirtualAllocEx;
  ImportHook hook(::GetModuleHandleW(OwnUsvfsDll), "VirtualAllocEx",
                  &noMemoryInOthers);
  if (!hook.placed()) {
    std::exit(2);
  }
  g_realVirtualAllocEx = hook.real<decltype(&::VirtualAllocEx)>();

  wchar_t program[MAX_PATH];
  GetModuleFileNameW(nullptr, program, MAX_PATH);
  std::wstring command = L"\"" + std::wstring(program) + L"\" --gtest_list_tests";
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  HANDLE nul = ::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit,
                             OPEN_EXISTING, 0, nullptr);
  STARTUPINFOW si{};
  si.cb         = sizeof(si);
  si.dwFlags    = STARTF_USESTDHANDLES;
  si.hStdOutput = nul;
  si.hStdError  = nul;
  PROCESS_INFORMATION pi{};
  if (!::CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    std::exit(3);
  }
  // not left suspended: it runs to its end
  if (::WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) {
    ::TerminateProcess(pi.hProcess, 1);
    std::exit(4);
  }
  DWORD code = 99;
  ::GetExitCodeProcess(pi.hProcess, &code);
  std::exit(code == 0 ? 0 : 5);
}
}  // namespace

TEST(HookedProcess, AProgramThatCannotBeInjectedStillStarts)
{
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  EXPECT_EXIT(startWithoutInjection(), ::testing::ExitedWithCode(0), "");
}

int main(int argc, char** argv)
{
  using namespace test;

  // a copy of this program standing in for usvfs_proxy_x86.exe
  if (argc > 1 && std::strcmp(argv[1], "--instance") == 0) {
    if (::GetEnvironmentVariableW(L"USVFS_TEST_PROXY_SLEEPS", nullptr, 0) != 0) {
      ::Sleep(60000);
    }
    // one that fails, as the proxy does when it can't inject
    wchar_t code[16] = {};
    if (::GetEnvironmentVariableW(L"USVFS_TEST_PROXY_EXIT_CODE", code, 16) != 0) {
      return _wtoi(code);
    }
    return 0;
  }

  auto dllPath = path_of_usvfs_lib(platform_dependant_executable("usvfs", "dll"));
  ScopedLoadLibrary loadDll(dllPath.c_str());
  if (!loadDll) {
    std::wcerr << L"failed to load usvfs dll: " << dllPath.c_str() << L", "
               << GetLastError() << std::endl;
    return 1;
  }

  // note: this makes the logger available only to functions statically linked to the
  // test binary, not those called in the dll
  auto logger = spdlog::stdout_logger_mt("usvfs");
  logger->set_level(spdlog::level::warn);
  testing::InitGoogleTest(&argc, argv);
  int res = RUN_ALL_TESTS();

  return res;
}

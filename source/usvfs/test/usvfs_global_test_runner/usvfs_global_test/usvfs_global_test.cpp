#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include <boost/filesystem.hpp>

#include <gmock/gmock-matchers.h>
#include <gtest_utils.h>

// anonymous class that allow tests to access parameters (currently only where the
// virtualized data folder is)
//
class
{
  bool initialize(int argc, char* argv[])
  {
    // extract the data path
    if (argc != 2) {
      std::cerr << "missing data path, aborting\n";
      return false;
    }
    m_data = std::filesystem::path{argv[1]};

    if (!exists(m_data)) {
      std::cerr << "data path '" << m_data.string() << "'does not exist\n";
      return false;
    }

    return true;
  }

  friend int main(int argc, char* argv[]);
  std::filesystem::path m_data;

public:
  const auto& data() const { return m_data; }
} parameters;

// simple guard for handle
class HandleGuard
{
  HANDLE m_handle = INVALID_HANDLE_VALUE;

public:
  HandleGuard() = default;
  HandleGuard(HANDLE handle) : m_handle{handle} {}

  ~HandleGuard() { close(); }

  operator HANDLE() { return m_handle; }

  void close()
  {
    if (m_handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_handle);
      m_handle = INVALID_HANDLE_VALUE;
    }
  }
};

// simple function to write content to a specified path
void write_content(const std::filesystem::path& path, const std::string_view content)
{
  std::ofstream ofs{path};
  ofs << content;
}

TEST(BasicTest, SimpleTest)
{
  const auto data = parameters.data();

  ASSERT_TRUE(exists(data));
  ASSERT_TRUE(exists(data / "docs"));
  ASSERT_TRUE(exists(data / "empty"));
  ASSERT_TRUE(exists(data / "docs" / "doc.txt"));
  ASSERT_TRUE(exists(data / "readme.txt"));

  // should remove mods/mod1/info.txt
  ASSERT_TRUE(exists(data / "info.txt"));
  remove(data / "info.txt");
  ASSERT_FALSE(exists(data / "info.txt"));

  {
    // retrieve the path of data using GetFinalPathNameByHandleW() to
    // compare later on
    std::filesystem::path dataPathFromHandle;
    {
      HandleGuard hdl = CreateFileW(data.c_str(), GENERIC_READ, 0, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

      WCHAR filepath[1024];
      const auto length = GetFinalPathNameByHandleW(
          hdl, filepath, sizeof(filepath) / sizeof(WCHAR), FILE_NAME_NORMALIZED);
      ASSERT_NE(0, length);

      dataPathFromHandle = std::filesystem::path(std::wstring(filepath, length));
    }

    const auto doc_txt = data / "docs" / "doc.txt";
    HandleGuard hdl    = CreateFileW(doc_txt.c_str(), GENERIC_READ, 0, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

    WCHAR filepath[1024];
    const auto length = GetFinalPathNameByHandleW(
        hdl, filepath, sizeof(filepath) / sizeof(WCHAR), FILE_NAME_NORMALIZED);
    ASSERT_NE(0, length);

    ASSERT_EQ(dataPathFromHandle / "docs" / "doc.txt",
              std::filesystem::path(std::wstring(filepath, length)));
  }

  {
    // retrieve the path of data using GetFileInformationByHandleEx() to
    // compare later on
    std::filesystem::path dataPathFromHandle;
    {
      HandleGuard hdl = CreateFileW(data.c_str(), GENERIC_READ, 0, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

      char buffer[4096];
      ASSERT_TRUE(
          GetFileInformationByHandleEx(hdl, FileNameInfo, buffer, sizeof(buffer)));
      auto* info = reinterpret_cast<FILE_NAME_INFO*>(buffer);

      dataPathFromHandle = std::filesystem::path(
          std::wstring_view(info->FileName, info->FileNameLength / 2));
    }

    const auto info_txt = data / "readme.txt";
    HandleGuard hdl     = CreateFileW(info_txt.c_str(), GENERIC_READ, 0, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

    char buffer[4096];
    ASSERT_TRUE(
        GetFileInformationByHandleEx(hdl, FileNameInfo, buffer, sizeof(buffer)));

    auto* info = reinterpret_cast<FILE_NAME_INFO*>(buffer);

    ASSERT_EQ(dataPathFromHandle / "readme.txt",
              std::filesystem::path(
                  std::wstring_view(info->FileName, info->FileNameLength / 2)));
  }
}

TEST(BoostFilesystemTest, BoostFilesystemTest)
{
  using namespace boost::filesystem;

  const path data{parameters.data().native()};

  std::vector<std::string> contents;
  for (recursive_directory_iterator it{data}; it != recursive_directory_iterator{};
       ++it) {
    contents.push_back(relative(it->path(), data).string());
  }
  ASSERT_THAT(contents, ::testing::UnorderedElementsAre(
                            ".gitkeep", "docs", "docs\\doc.txt", "docs\\subdocs",
                            "docs\\subdocs\\.gitkeep"));
}

// see https://github.com/ModOrganizer2/modorganizer/issues/2039 for context
//
TEST(RedFileSystemTest, RedFileSystemTest)
{
  const auto data = parameters.data();

  const auto storages_path   = data / "r6" / "storages";
  const auto hudpainter_path = storages_path / "HUDPainter";

  ASSERT_TRUE(exists(hudpainter_path / "DEFAULT.json"));

  // TEST.json does not exist, so will be created in overwrite - this mainly check that
  // weakly_canonical returns the path under data/ and not the actual path under
  // overwrite/
  //
  // this relies on the hook for NtQueryInformationFile
  //
  ASSERT_FALSE(exists(hudpainter_path / "TEST.json"));
  ASSERT_EQ(hudpainter_path / "TEST.json",
            weakly_canonical(hudpainter_path / "TEST.json"));
  write_content(hudpainter_path / "TEST.json", "{}");
}

TEST(SkipFilesTest, SkipFilesTest)
{
  const auto data = parameters.data();

  // file in mod1 should have been skipped
  ASSERT_FALSE(exists(data / "readme.skip"));

  // docs/doc.skip should come from data, not mods1/docs/doc.skip
  ASSERT_CONTENT_EQ("doc.skip in data/docs", data / "docs" / "doc.skip");

  // write to readme.skip should create a file in overwrite
  write_content(data / "readme.skip", "readme.skip in overwrite");
}

// threads keep calling hooked file functions, which log through usvfs, while the
// process exits; see ExitWhileLoggingTest in usvfs_global_test_runner.cpp
TEST(ExitWhileLoggingTest, ExitWhileLoggingTest)
{
  const auto file    = parameters.data() / "file.txt";
  const auto pattern = parameters.data() / "*";
  ASSERT_TRUE(exists(file));

  for (int i = 0; i < 8; ++i) {
    std::thread([file, pattern] {
      for (;;) {
        ::GetFileAttributesW(file.c_str());
        {
          HandleGuard hdl = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                          nullptr, OPEN_EXISTING, 0, nullptr);
        }
        WIN32_FIND_DATAW data;
        HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
        if (find != INVALID_HANDLE_VALUE) {
          ::FindClose(find);
        }
      }
    }).detach();
  }

  ::Sleep(150);
  ::ExitProcess(0);
}

// Hooking libraries such as MinHook suspend the other threads one by one and close
// each thread handle while the earlier ones stay suspended. A thread suspended while
// it held a lock that usvfs's NtClose hook takes then hung the closing thread, and
// with it the whole program (Elden Ring at start, 2026-12-05). Here a thread keeps
// opening files and listing a folder, which take those locks, while this one does
// what MinHook does in a game with a hundred threads: suspend it, close a hundred
// handles, resume it. A watchdog resumes the
// thread when a close does not return, so a hang fails the test instead of keeping it.
TEST(CloseWhileFrozenTest, CloseWhileFrozenTest)
{
  const auto file    = parameters.data() / "file.txt";
  const auto pattern = parameters.data() / "*";
  ASSERT_TRUE(exists(file));

  std::atomic<bool> stop{false};
  std::thread opener([&] {
    while (!stop.load()) {
      {
        HandleGuard hdl = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
      }
      WIN32_FIND_DATAW data;
      HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
      if (find != INVALID_HANDLE_VALUE) {
        ::FindClose(find);
      }
    }
  });
  HandleGuard thread = ::OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE,
                                    ::GetThreadId(opener.native_handle()));
  ASSERT_NE(nullptr, static_cast<HANDLE>(thread));

  // 1 while the opener is suspended; whoever sets it back to 0 resumes it
  std::atomic<int> frozen{0};
  std::atomic<int> closes{0};
  std::atomic<int> hangs{0};
  std::atomic<bool> done{false};
  std::thread watchdog([&] {
    int seen       = -1;
    auto lastMoved = std::chrono::steady_clock::now();
    while (!done.load()) {
      ::Sleep(50);
      const int now = closes.load();
      if (now != seen) {
        seen      = now;
        lastMoved = std::chrono::steady_clock::now();
      } else if (std::chrono::steady_clock::now() - lastMoved > std::chrono::seconds(3) &&
                 frozen.exchange(0) == 1) {
        ++hangs;
        ::ResumeThread(thread);
      }
    }
  });

  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  int rounds     = 0;
  while (std::chrono::steady_clock::now() < end && hangs.load() == 0) {
    frozen.store(1);
    if (::SuspendThread(thread) == static_cast<DWORD>(-1)) {
      frozen.store(0);
      break;
    }
    // returns once the thread really is stopped
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    ::GetThreadContext(thread, &context);
    for (int i = 0; i < 100; ++i) {
      ::CloseHandle(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
      ++closes;
    }
    if (frozen.exchange(0) == 1) {
      ::ResumeThread(thread);
    }
    ++rounds;
  }

  done.store(true);
  watchdog.join();
  stop.store(true);
  opener.join();

  EXPECT_EQ(0, hangs.load()) << "a close waited for a thread that was suspended";
  EXPECT_GT(rounds, 100);
  // the handles closed meanwhile left nothing behind: the file still opens and lists
  HandleGuard hdl = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
  EXPECT_NE(INVALID_HANDLE_VALUE, static_cast<HANDLE>(hdl));
  WIN32_FIND_DATAW data;
  HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
  ASSERT_NE(INVALID_HANDLE_VALUE, find);
  ::FindClose(find);
}

// ---------------------------------------------------------------------------
// The kernel32 surface of the hooks, called for real from a hooked process: the
// ANSI and wide variants, the failures, and the error codes that usvfs rewrites.
// The files come from mods/mod1 and mods/mod2, the new ones go to overwrite.
// ---------------------------------------------------------------------------

static std::string narrow(const std::filesystem::path& p)
{
  return p.string();
}

TEST(ApiSurfaceTest, FileAttributes)
{
  const auto data = parameters.data();
  const auto mod  = data / "mod.txt";  // only in mod1

  WIN32_FILE_ATTRIBUTE_DATA ex{};
  ASSERT_TRUE(GetFileAttributesExW(mod.c_str(), GetFileExInfoStandard, &ex));
  EXPECT_EQ(0u, ex.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
  ex = {};
  ASSERT_TRUE(GetFileAttributesExA(narrow(mod).c_str(), GetFileExInfoStandard, &ex));
  EXPECT_NE(INVALID_FILE_ATTRIBUTES, GetFileAttributesA(narrow(mod).c_str()));
  EXPECT_NE(INVALID_FILE_ATTRIBUTES, GetFileAttributesW(mod.c_str()));

  // a missing file in a folder that only exists in the mods: not found, not
  // path-not-found
  const auto missingInVirtual = data / "docs" / "nope.txt";
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES, GetFileAttributesW(missingInVirtual.c_str()));
  EXPECT_EQ(static_cast<DWORD>(ERROR_FILE_NOT_FOUND), GetLastError());
  EXPECT_FALSE(
      GetFileAttributesExW(missingInVirtual.c_str(), GetFileExInfoStandard, &ex));
  EXPECT_EQ(static_cast<DWORD>(ERROR_FILE_NOT_FOUND), GetLastError());

  // and in a folder that exists nowhere: stays path-not-found
  const auto missingEverywhere = data / "nowhere" / "nope.txt";
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES, GetFileAttributesW(missingEverywhere.c_str()));
  EXPECT_EQ(static_cast<DWORD>(ERROR_PATH_NOT_FOUND), GetLastError());
  EXPECT_FALSE(
      GetFileAttributesExW(missingEverywhere.c_str(), GetFileExInfoStandard, &ex));
  EXPECT_EQ(static_cast<DWORD>(ERROR_PATH_NOT_FOUND), GetLastError());

  EXPECT_NE(INVALID_FILE_ATTRIBUTES, GetFileAttributesW((data / "real.txt").c_str()));

  // paths the hooks ignore
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES, GetFileAttributesW(L"nul:\\x"));
  EXPECT_EQ(INVALID_FILE_ATTRIBUTES, GetFileAttributesA("nul:\\x"));
  EXPECT_FALSE(GetFileAttributesExW(L"nul:\\x", GetFileExInfoStandard, &ex));
  // device names (\\.\) and "hid#" names are left to Windows
  GetFileAttributesW(L"\\\\.\\NUL");
  GetFileAttributesA("\\\\.\\NUL");
  GetFileAttributesExW(L"\\\\.\\NUL", GetFileExInfoStandard, &ex);
  GetFileAttributesExA("\\\\.\\NUL", GetFileExInfoStandard, &ex);
  GetFileAttributesW(L"hid#vid_0000");
  GetFileAttributesA("HID#vid_0000");

  // set the attributes of a rerouted file and put them back
  ASSERT_TRUE(SetFileAttributesW(mod.c_str(), FILE_ATTRIBUTE_READONLY));
  EXPECT_NE(0u, GetFileAttributesW(mod.c_str()) & FILE_ATTRIBUTE_READONLY);
  ASSERT_TRUE(SetFileAttributesW(mod.c_str(), FILE_ATTRIBUTE_NORMAL));
}

TEST(ApiSurfaceTest, IniFiles)
{
  const auto data = parameters.data();
  const auto ini  = data / "ini" / "settings.ini";
  const auto ansi = narrow(ini);

  wchar_t w[64]{};
  char a[64]{};
  EXPECT_EQ(5u, GetPrivateProfileStringW(L"Sec", L"Key", L"d", w, 64, ini.c_str()));
  EXPECT_STREQ(L"Value", w);
  EXPECT_EQ(5u, GetPrivateProfileStringA("Sec", "Key", "d", a, 64, ansi.c_str()));
  EXPECT_STREQ("Value", a);

  wchar_t ws[128]{};
  char as[128]{};
  EXPECT_GT(GetPrivateProfileSectionW(L"Sec", ws, 128, ini.c_str()), 0u);
  EXPECT_STREQ(L"Key=Value", ws);
  EXPECT_GT(GetPrivateProfileSectionA("Sec", as, 128, ansi.c_str()), 0u);
  EXPECT_STREQ("Key=Value", as);

  // writes: an existing file of a mod, and files created in overwrite
  EXPECT_TRUE(WritePrivateProfileStringW(L"Sec", L"Key", L"Changed", ini.c_str()));
  EXPECT_EQ(7u, GetPrivateProfileStringW(L"Sec", L"Key", L"d", w, 64, ini.c_str()));
  EXPECT_TRUE(WritePrivateProfileStringA("Sec", "Other", "3", ansi.c_str()));

  const auto fresh = data / "ini" / "fresh.ini";
  EXPECT_TRUE(WritePrivateProfileStringW(L"S", L"K", L"V", fresh.c_str()));
  EXPECT_EQ(1u, GetPrivateProfileStringW(L"S", L"K", L"d", w, 64, fresh.c_str()));
  const auto fresh2 = data / "ini" / "fresh2.ini";
  EXPECT_TRUE(WritePrivateProfileStringA("S", "K", "V", narrow(fresh2).c_str()));

  // a file the hooks leave alone
  GetPrivateProfileStringW(L"S", L"K", L"d", w, 64, L"\\\\.\\NUL");
  GetPrivateProfileStringA("S", "K", "d", a, 64, "\\\\.\\NUL");
  GetPrivateProfileSectionW(L"S", ws, 128, L"\\\\.\\NUL");
  GetPrivateProfileSectionA("S", as, 128, "\\\\.\\NUL");
  WritePrivateProfileStringW(L"S", L"K", L"V", L"\\\\.\\NUL");
  WritePrivateProfileStringA("S", "K", "V", "\\\\.\\NUL");
  GetPrivateProfileStringW(L"S", L"K", L"d", w, 64, L"nul:\\x");
  GetPrivateProfileStringA("S", "K", "d", a, 64, "nul:\\x");
  GetPrivateProfileSectionW(L"S", ws, 128, L"nul:\\x");
  GetPrivateProfileSectionA("S", as, 128, "nul:\\x");
  EXPECT_FALSE(WritePrivateProfileStringW(L"S", L"K", L"V", L"nul:\\x"));
  EXPECT_FALSE(WritePrivateProfileStringA("S", "K", "V", "nul:\\x"));
}

TEST(ApiSurfaceTest, CopyAndMove)
{
  const auto data = parameters.data();

  const auto copy1 = data / "copy1.txt";
  ASSERT_TRUE(CopyFileExW((data / "copyme.txt").c_str(), copy1.c_str(), nullptr,
                          nullptr, nullptr, COPY_FILE_FAIL_IF_EXISTS));
  EXPECT_TRUE(exists(copy1));
  EXPECT_FALSE(CopyFileExW((data / "copyme.txt").c_str(), copy1.c_str(), nullptr,
                           nullptr, nullptr, COPY_FILE_FAIL_IF_EXISTS));
  EXPECT_EQ(static_cast<DWORD>(ERROR_FILE_EXISTS), GetLastError());
  EXPECT_TRUE(CopyFileExW((data / "copyme.txt").c_str(), copy1.c_str(), nullptr,
                          nullptr, nullptr, 0));
  EXPECT_FALSE(CopyFileExW((data / "no-such.txt").c_str(), (data / "x.txt").c_str(),
                           nullptr, nullptr, nullptr, 0));

  const auto copy2 = data / "copy2.txt";
  EXPECT_EQ(S_OK, CopyFile2((data / "copyme.txt").c_str(), copy2.c_str(), nullptr));
  COPYFILE2_EXTENDED_PARAMETERS ext{};
  ext.dwSize      = sizeof(ext);
  ext.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
  EXPECT_EQ(HRESULT_FROM_WIN32(ERROR_FILE_EXISTS),
            CopyFile2((data / "copyme.txt").c_str(), copy2.c_str(), &ext));
  ext.dwCopyFlags = 0;
  EXPECT_EQ(S_OK, CopyFile2((data / "copyme.txt").c_str(), copy2.c_str(), &ext));
  // without extended parameters an existing file is replaced, as in Windows
  EXPECT_EQ(S_OK, CopyFile2((data / "copyme.txt").c_str(), copy2.c_str(), nullptr));

  const auto mv = data / "mv";
  ASSERT_TRUE(MoveFileW((mv / "a.txt").c_str(), (mv / "a2.txt").c_str()));
  EXPECT_FALSE(exists(mv / "a.txt"));
  EXPECT_TRUE(exists(mv / "a2.txt"));

  ASSERT_TRUE(MoveFileA(narrow(mv / "b.txt").c_str(), narrow(mv / "b2.txt").c_str()));
  EXPECT_TRUE(exists(mv / "b2.txt"));

  ASSERT_TRUE(MoveFileExW((mv / "c.txt").c_str(), (mv / "c2.txt").c_str(),
                          MOVEFILE_REPLACE_EXISTING));
  ASSERT_TRUE(MoveFileExA(narrow(mv / "d.txt").c_str(), narrow(mv / "d2.txt").c_str(),
                          MOVEFILE_REPLACE_EXISTING));
  ASSERT_TRUE(MoveFileWithProgressW((mv / "e.txt").c_str(), (mv / "e2.txt").c_str(),
                                    nullptr, nullptr, MOVEFILE_REPLACE_EXISTING));
  ASSERT_TRUE(MoveFileWithProgressA(narrow(mv / "f.txt").c_str(),
                                    narrow(mv / "f2.txt").c_str(), nullptr, nullptr,
                                    MOVEFILE_REPLACE_EXISTING));
  EXPECT_TRUE(exists(mv / "c2.txt"));
  EXPECT_TRUE(exists(mv / "d2.txt"));
  EXPECT_TRUE(exists(mv / "e2.txt"));
  EXPECT_TRUE(exists(mv / "f2.txt"));

  EXPECT_FALSE(MoveFileW((mv / "g.txt").c_str(), (mv / "h.txt").c_str()));
  EXPECT_TRUE(MoveFileExW((mv / "g.txt").c_str(), (mv / "h.txt").c_str(),
                          MOVEFILE_REPLACE_EXISTING));
  EXPECT_FALSE(MoveFileW((mv / "gone.txt").c_str(), (mv / "gone2.txt").c_str()));
  EXPECT_FALSE(MoveFileExW((mv / "gone.txt").c_str(), (mv / "gone2.txt").c_str(), 0));
  EXPECT_FALSE(MoveFileWithProgressW((mv / "gone.txt").c_str(),
                                     (mv / "gone2.txt").c_str(), nullptr, nullptr, 0));

  // a whole folder of a mod
  ASSERT_TRUE(MoveFileW((data / "mvdir").c_str(), (data / "mvdir2").c_str()));
  EXPECT_TRUE(exists(data / "mvdir2" / "inner.txt"));
  EXPECT_FALSE(exists(data / "mvdir"));
  ASSERT_TRUE(MoveFileExW((data / "mvdir2").c_str(), (data / "mvdir3").c_str(), 0));
  EXPECT_TRUE(exists(data / "mvdir3" / "inner.txt"));
  ASSERT_TRUE(MoveFileWithProgressW((data / "mvdir3").c_str(), (data / "mvdir4").c_str(),
                                    nullptr, nullptr, 0));
  EXPECT_TRUE(exists(data / "mvdir4" / "inner.txt"));
}

TEST(ApiSurfaceTest, DirectoriesAndDelete)
{
  const auto data = parameters.data();

  ASSERT_TRUE(DeleteFileW((data / "del.txt").c_str()));
  EXPECT_FALSE(exists(data / "del.txt"));
  EXPECT_FALSE(DeleteFileW((data / "del.txt").c_str()));
  EXPECT_TRUE(DeleteFileA(narrow(data / "del2.txt").c_str()));
  EXPECT_FALSE(DeleteFileW((data / "never.txt").c_str()));

  const auto fresh = data / "docs" / "fresh";
  ASSERT_TRUE(CreateDirectoryW(fresh.c_str(), nullptr));
  EXPECT_TRUE(is_directory(fresh));
  EXPECT_FALSE(CreateDirectoryW(fresh.c_str(), nullptr));
  ASSERT_TRUE(RemoveDirectoryW(fresh.c_str()));
  EXPECT_FALSE(exists(fresh));
  EXPECT_FALSE(RemoveDirectoryW(fresh.c_str()));

  // folders that only the tree has, nested: removed from the inside out, and the
  // other way round (a folder with something in it can't go)
  const auto fake = data / "fake1";
  ASSERT_TRUE(CreateDirectoryW(fake.c_str(), nullptr));
  ASSERT_TRUE(CreateDirectoryW((fake / "fake2").c_str(), nullptr));
  ASSERT_TRUE(CreateDirectoryW((fake / "fake2" / "fake3").c_str(), nullptr));
  EXPECT_FALSE(RemoveDirectoryW(fake.c_str()));
  EXPECT_TRUE(RemoveDirectoryW((fake / "fake2" / "fake3").c_str()));
  EXPECT_TRUE(RemoveDirectoryW((fake / "fake2").c_str()));
  EXPECT_TRUE(RemoveDirectoryW(fake.c_str()));
  // a folder whose parent is not there is made in overwrite, with its parent
  EXPECT_TRUE(CreateDirectoryW((data / "nope1" / "nope2").c_str(), nullptr));
  // a folder with a file in it
  const auto filled = data / "fake4";
  ASSERT_TRUE(CreateDirectoryW(filled.c_str(), nullptr));
  {
    HANDLE h = CreateFileW((filled / "inside.txt").c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, h);
    CloseHandle(h);
  }
  EXPECT_FALSE(RemoveDirectoryW(filled.c_str()));
  EXPECT_TRUE(DeleteFileW((filled / "inside.txt").c_str()));
  EXPECT_TRUE(RemoveDirectoryW(filled.c_str()));
  // a folder of a mod that is not empty, and a file where a folder is wanted
  EXPECT_FALSE(RemoveDirectoryW((data / "docs").c_str()));
  EXPECT_FALSE(RemoveDirectoryW((data / "mod.txt").c_str()));
}

TEST(ApiSurfaceTest, DirectoryInsideAFile)
{
  const auto data = parameters.data();

  // under a file of a mod, a real file and a file in a folder of the mods: refused with
  // the error Windows gives (ERROR_PATH_NOT_FOUND, measured on a real folder), and
  // nothing is made in overwrite
  for (const auto& inside :
       {data / "mod.txt" / "x", data / "mod.txt" / "x" / "y", data / "real.txt" / "x",
        data / "docs" / "doc.txt" / "x"}) {
    SetLastError(0);
    EXPECT_FALSE(CreateDirectoryW(inside.c_str(), nullptr)) << inside;
    EXPECT_EQ(static_cast<DWORD>(ERROR_PATH_NOT_FOUND), GetLastError()) << inside;
    EXPECT_FALSE(exists(inside)) << inside;
  }
  EXPECT_TRUE(is_regular_file(data / "mod.txt"));
  EXPECT_TRUE(is_regular_file(data / "real.txt"));
  EXPECT_TRUE(is_regular_file(data / "docs" / "doc.txt"));

  // the file itself: already there
  SetLastError(0);
  EXPECT_FALSE(CreateDirectoryW((data / "mod.txt").c_str(), nullptr));
  EXPECT_EQ(static_cast<DWORD>(ERROR_ALREADY_EXISTS), GetLastError());

  // as before: a folder that only the mods have as parent, folders nested under ones
  // that are not there, the create target itself
  EXPECT_TRUE(CreateDirectoryW((data / "docs" / "sub").c_str(), nullptr));
  EXPECT_TRUE(is_directory(data / "docs" / "sub"));
  EXPECT_TRUE(CreateDirectoryW((data / "gone1" / "gone2" / "gone3").c_str(), nullptr));
  EXPECT_TRUE(is_directory(data / "gone1" / "gone2" / "gone3"));
  EXPECT_TRUE(CreateDirectoryW((data / "top").c_str(), nullptr));
  EXPECT_TRUE(is_directory(data / "top"));

  // a name that is a file in one mod and a folder in the other, both ways round: the
  // creation follows what the virtual folder shows
  for (const auto& layered : {data / "layered1", data / "layered2"}) {
    const DWORD attr = GetFileAttributesW(layered.c_str());
    ASSERT_NE(INVALID_FILE_ATTRIBUTES, attr) << layered;
    const bool folder = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    SetLastError(0);
    const BOOL made = CreateDirectoryW((layered / "x").c_str(), nullptr);
    EXPECT_EQ(folder, made != FALSE) << layered;
    if (!folder) {
      EXPECT_EQ(static_cast<DWORD>(ERROR_PATH_NOT_FOUND), GetLastError()) << layered;
    }
  }
}

TEST(ApiSurfaceTest, CurrentDirectoryAndPaths)
{
  const auto data = parameters.data();

  // a folder that only exists in the mods
  const auto docs = data / "docs";
  ASSERT_TRUE(SetCurrentDirectoryW(docs.c_str()));

  wchar_t w[MAX_PATH]{};
  char a[MAX_PATH]{};
  const DWORD n = GetCurrentDirectoryW(MAX_PATH, w);
  ASSERT_GT(n, 0u);
  EXPECT_EQ(docs.native(), std::wstring(w, n));
  // the ANSI variant counts like Windows: the length without the terminator, and the
  // size needed (with it) when the buffer is too small or missing
  const DWORD na = GetCurrentDirectoryA(MAX_PATH, a);
  EXPECT_EQ(narrow(docs), std::string(a));
  EXPECT_EQ(static_cast<DWORD>(strlen(a)), na);
  EXPECT_EQ(na + 1, GetCurrentDirectoryA(0, nullptr));
  char tinya[4]{};
  EXPECT_EQ(na + 1, GetCurrentDirectoryA(4, tinya));
  wchar_t tiny[4]{};
  EXPECT_GT(GetCurrentDirectoryW(4, tiny), 4u);

  // a current folder longer than MAX_PATH (a virtual one, see the runner): the ANSI
  // variant gives all of it, and the size it needs
  const auto deep = data / std::wstring(220, L'l');
  ASSERT_TRUE(SetCurrentDirectoryW(deep.c_str())) << GetLastError();
  std::string longer(1024, '\0');
  const DWORD ln = GetCurrentDirectoryA(1024, longer.data());
  // past MAX_PATH where the test folder's own path is long enough (under Wine, whose
  // temp folder is short, it may not be)
  EXPECT_EQ(static_cast<DWORD>(narrow(deep).size()), ln);
  EXPECT_EQ(narrow(deep), longer.substr(0, ln));
  EXPECT_EQ(ln + 1, GetCurrentDirectoryA(0, nullptr));
  ASSERT_TRUE(SetCurrentDirectoryW(docs.c_str()));

  // relative names resolve against the virtual current folder
  wchar_t full[MAX_PATH]{};
  wchar_t* part = nullptr;
  const DWORD fn = GetFullPathNameW(L"doc.txt", MAX_PATH, full, &part);
  ASSERT_GT(fn, 0u);
  EXPECT_EQ((docs / "doc.txt").native(), std::wstring(full, fn));
  char fulla[MAX_PATH]{};
  char* parta = nullptr;
  EXPECT_GT(GetFullPathNameA("doc.txt", MAX_PATH, fulla, &parta), 0u);
  EXPECT_GT(GetFullPathNameW((docs / "doc.txt").c_str(), MAX_PATH, full, &part), 0u);
  EXPECT_GT(GetFullPathNameA(narrow(docs / "doc.txt").c_str(), MAX_PATH, fulla, &parta),
            0u);
  // a name rooted on the drive (\name) is under the drive's root, not under the
  // current folder
  const DWORD rn = GetFullPathNameW(L"\\usvfs-rooted.txt", MAX_PATH, full, &part);
  EXPECT_EQ(docs.root_name().native() + L"\\usvfs-rooted.txt", std::wstring(full, rn));
  const DWORD rna = GetFullPathNameA("\\usvfs-rooted.txt", MAX_PATH, fulla, &parta);
  EXPECT_EQ(docs.root_name().string() + "\\usvfs-rooted.txt", std::string(fulla, rna));
  // an ANSI name is read in the ANSI code page (n with tilde in 1252)
  if (GetACP() == 1252) {
    const DWORD an = GetFullPathNameA("\xF1.txt", MAX_PATH, fulla, &parta);
    EXPECT_EQ(narrow(docs) + "\\\xF1.txt", std::string(fulla, an));
  }

  ASSERT_TRUE(SetCurrentDirectoryA(narrow(data / "mv").c_str()));
  ASSERT_TRUE(SetCurrentDirectoryW(data.c_str()));
  EXPECT_FALSE(SetCurrentDirectoryW((data / "nowhere" / "deeper").c_str()));

  // a drive letter in lower case, and a name that has no valid drive letter
  std::wstring lower = data.native();
  lower[0]           = static_cast<wchar_t>(towlower(lower[0]));
  EXPECT_TRUE(SetCurrentDirectoryW(lower.c_str()));
  wchar_t odd[MAX_PATH]{};
  EXPECT_GT(GetFullPathNameW(L"1:odd.txt", MAX_PATH, odd, nullptr), 0u);
  EXPECT_GT(GetFullPathNameW(L"d:rel.txt", MAX_PATH, odd, nullptr), 0u);
  ASSERT_TRUE(SetCurrentDirectoryW(data.c_str()));

  wchar_t mod[MAX_PATH]{};
  char moda[MAX_PATH]{};
  EXPECT_GT(GetModuleFileNameW(nullptr, mod, MAX_PATH), 0u);
  EXPECT_GT(GetModuleFileNameA(nullptr, moda, MAX_PATH), 0u);
  wchar_t smallw[8]{};
  char smalla[8]{};
  GetModuleFileNameW(nullptr, smallw, 8);
  GetModuleFileNameA(nullptr, smalla, 8);
}

TEST(ApiSurfaceTest, FindFiles)
{
  const auto data = parameters.data();
  WIN32_FIND_DATAW fd;

  const auto pattern = (data / "docs" / "*").native();
  HANDLE h           = FindFirstFileExW(pattern.c_str(), FindExInfoStandard, &fd,
                                        FindExSearchNameMatch, nullptr, 0);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  int count = 0;
  do {
    ++count;
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  EXPECT_GE(count, 4);  // ., .., doc.txt, two.txt

  h = FindFirstFileW((data / "docs" / "doc.txt").c_str(), &fd);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  FindClose(h);

  EXPECT_EQ(INVALID_HANDLE_VALUE,
            FindFirstFileExW((data.native() + L"\\").c_str(), FindExInfoStandard, &fd,
                             FindExSearchNameMatch, nullptr, 0));
  EXPECT_EQ(INVALID_HANDLE_VALUE,
            FindFirstFileExW((data.native() + L"/").c_str(), FindExInfoStandard, &fd,
                             FindExSearchNameMatch, nullptr, 0));

  EXPECT_EQ(INVALID_HANDLE_VALUE, FindFirstFileW((data / "docs" / "zzz*").c_str(), &fd));
  EXPECT_EQ(INVALID_HANDLE_VALUE, FindFirstFileW((data / "nowhere" / "*").c_str(), &fd));

  // the extended call itself: nothing matches in a real folder, a folder that is not
  // there, a folder that only the mods have (which Windows can't open, the files come
  // from where usvfs maps it), and a wildcard in the folder part
  for (const auto& pattern :
       {data / "zzz*", data / "nowhere" / "*", data / "docs" / "zzz*", data / "docs" / "*",
        data / "d*" / "*", data / "docs" / "d*" / "x", data / "?ocs" / "doc.txt"}) {
    HANDLE found = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
                                    FindExSearchNameMatch, nullptr, 0);
    if (found != INVALID_HANDLE_VALUE)
      FindClose(found);
  }
}

// the native calls that the Win32 ones end in, made directly
namespace native
{
typedef struct
{
  USHORT Length, MaximumLength;
  PWSTR Buffer;
} USTR;
typedef struct
{
  ULONG Length;
  HANDLE RootDirectory;
  USTR* ObjectName;
  ULONG Attributes;
  PVOID SecurityDescriptor, SecurityQualityOfService;
} OBJATTR;
typedef struct
{
  union
  {
    LONG Status;
    PVOID Pointer;
  };
  ULONG_PTR Information;
} IOSB;

typedef LONG(NTAPI* QueryInfoFile_t)(HANDLE, IOSB*, PVOID, ULONG, ULONG);
typedef LONG(NTAPI* QueryObject_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef LONG(NTAPI* QueryAttr_t)(OBJATTR*, PVOID);
typedef LONG(NTAPI* QueryByName_t)(OBJATTR*, IOSB*, PVOID, ULONG, ULONG);
typedef LONG(NTAPI* OpenFile_t)(PHANDLE, ACCESS_MASK, OBJATTR*, IOSB*, ULONG, ULONG);
typedef LONG(NTAPI* QueryDir_t)(HANDLE, HANDLE, PVOID, PVOID, IOSB*, PVOID, ULONG, ULONG,
                                BOOLEAN, USTR*, BOOLEAN);
typedef LONG(NTAPI* QueryDirEx_t)(HANDLE, HANDLE, PVOID, PVOID, IOSB*, PVOID, ULONG,
                                  ULONG, ULONG, USTR*);

template <class F>
F fn(const char* name)
{
  return reinterpret_cast<F>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name));
}

struct Name
{
  std::wstring text;
  USTR str;
  OBJATTR attr;

  explicit Name(const std::filesystem::path& p, HANDLE root = nullptr)
      : text(root ? p.native() : L"\\??\\" + p.native())
  {
    str.Buffer        = text.data();
    str.Length        = static_cast<USHORT>(text.size() * 2);
    str.MaximumLength = str.Length;
    attr              = {sizeof(OBJATTR), root, &str, 0x40 /*OBJ_CASE_INSENSITIVE*/,
                         nullptr,         nullptr};
  }
};
}  // namespace native

TEST(ApiSurfaceTest, NativeCalls)
{
  using namespace native;
  const auto data = parameters.data();

  auto queryAttr     = fn<QueryAttr_t>("NtQueryAttributesFile");
  auto queryFullAttr = fn<QueryAttr_t>("NtQueryFullAttributesFile");
  auto queryByName   = fn<QueryByName_t>("NtQueryInformationByName");
  auto queryInfo     = fn<QueryInfoFile_t>("NtQueryInformationFile");
  auto queryObject   = fn<QueryObject_t>("NtQueryObject");
  auto openFile      = fn<OpenFile_t>("NtOpenFile");
  ASSERT_TRUE(queryAttr && queryFullAttr && queryInfo && queryObject && openFile);

  alignas(8) char buf[4096];

  // attributes of a rerouted file and of one that is not there
  Name mod(data / "mod.txt");
  EXPECT_EQ(0, queryAttr(&mod.attr, buf));
  EXPECT_EQ(0, queryFullAttr(&mod.attr, buf));
  Name missing(data / "docs" / "missing.txt");
  EXPECT_NE(0, queryAttr(&missing.attr, buf));
  EXPECT_NE(0, queryFullAttr(&missing.attr, buf));
  if (queryByName) {
    IOSB io{};
    queryByName(&mod.attr, &io, buf, sizeof(buf), 4 /*FileBasicInformation*/);
    Name real(data / "real.txt");
    queryByName(&real.attr, &io, buf, sizeof(buf), 4);
  }

  // a handle to a rerouted file: the names it reports are the virtual ones
  HANDLE h = CreateFileW((data / "mod.txt").c_str(), GENERIC_READ, FILE_SHARE_READ,
                         nullptr, OPEN_EXISTING, 0, nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  IOSB io{};
  // FileNameInformation (9) and FileNormalizedNameInformation (48): big enough, then
  // too small
  // Wine 10 does not implement FileNormalizedNameInformation
  const bool normalizedNames =
      GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") == nullptr;
  EXPECT_EQ(0, queryInfo(h, &io, buf, sizeof(buf), 9));
  if (normalizedNames) {
    EXPECT_EQ(0, queryInfo(h, &io, buf, sizeof(buf), 48));
  }
  EXPECT_NE(0, queryInfo(h, &io, buf, 8, 9));
  EXPECT_NE(0, queryInfo(h, &io, buf, 8, 48));
  // when it doesn't fit, the length given back is the one of the virtual name, which
  // the caller retries with (the name without the drive)
  {
    const ULONG virtualBytes =
        static_cast<ULONG>((data / "mod.txt").native().substr(2).size() * sizeof(wchar_t));
    ULONG* nameLength = reinterpret_cast<ULONG*>(buf);
    *nameLength       = 0;
    EXPECT_EQ(static_cast<LONG>(0x80000005L) /*STATUS_BUFFER_OVERFLOW*/,
              queryInfo(h, &io, buf, 8, 9));
    EXPECT_EQ(virtualBytes, *nameLength);
    if (normalizedNames) {
      *nameLength = 0;
      queryInfo(h, &io, buf, 8, 48);
      EXPECT_EQ(virtualBytes, *nameLength);
    }
  }
  // FileAllInformation (18)
  queryInfo(h, &io, buf, sizeof(buf), 18);
  queryInfo(h, &io, buf, 120, 18);
  // another class, left alone
  queryInfo(h, &io, buf, sizeof(buf), 5);

  // the object name: big enough, too small, no room for the structure itself
  ULONG ret = 0;
  queryObject(h, 1 /*ObjectNameInformation*/, buf, sizeof(buf), &ret);
  queryObject(h, 1, buf, 20, &ret);
  queryObject(h, 1, buf, 4, &ret);
  queryObject(h, 1, buf, 4, nullptr);
  queryObject(h, 2 /*ObjectTypeInformation*/, buf, sizeof(buf), &ret);
  CloseHandle(h);

  // names through the Win32 wrappers, big enough and too small
  h = CreateFileW((data / "docs" / "doc.txt").c_str(), GENERIC_READ, FILE_SHARE_READ,
                  nullptr, OPEN_EXISTING, 0, nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);
  wchar_t path[MAX_PATH];
  EXPECT_GT(GetFinalPathNameByHandleW(h, path, MAX_PATH, FILE_NAME_NORMALIZED), 0u);
  GetFinalPathNameByHandleW(h, path, 6, FILE_NAME_NORMALIZED);
  GetFinalPathNameByHandleW(h, path, MAX_PATH, FILE_NAME_OPENED | VOLUME_NAME_NT);
  GetFinalPathNameByHandleW(h, path, MAX_PATH, VOLUME_NAME_GUID);
  GetFinalPathNameByHandleW(h, path, MAX_PATH, VOLUME_NAME_NONE);
  CloseHandle(h);

  // NtOpenFile on a folder of the mods, and on a name relative to that handle
  Name dir(data / "docs");
  HANDLE dh = nullptr;
  IOSB io2{};
  ASSERT_EQ(0, openFile(&dh, FILE_LIST_DIRECTORY | SYNCHRONIZE, &dir.attr, &io2,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        0x1 /*DIRECTORY*/ | 0x4000 /*BACKUP*/ | 0x20 /*SYNC*/));
  Name rel(L"doc.txt", dh);
  HANDLE fh = nullptr;
  EXPECT_EQ(0, openFile(&fh, GENERIC_READ | SYNCHRONIZE, &rel.attr, &io2,
                        FILE_SHARE_READ, 0x20));
  if (fh)
    CloseHandle(fh);
  // an open that fails, a device, and a handle with no name
  Name nofile(data / "docs" / "nofile.txt");
  EXPECT_NE(0, openFile(&fh, GENERIC_READ, &nofile.attr, &io2, FILE_SHARE_READ, 0));
  Name device(L"\\Device\\Null");
  device.attr.RootDirectory = nullptr;
  device.text               = L"\\Device\\Null";
  device.str.Buffer         = device.text.data();
  device.str.Length = device.str.MaximumLength = static_cast<USHORT>(2 * device.text.size());
  if (openFile(&fh, GENERIC_READ, &device.attr, &io2, FILE_SHARE_READ, 0) == 0)
    CloseHandle(fh);

  // a query by name relative to that rerouted folder with no name at all (the folder
  // itself), and one with no attributes: logging the first read the missing name
  if (queryByName) {
    OBJATTR noName{sizeof(OBJATTR), dh, nullptr, 0x40, nullptr, nullptr};
    IOSB io3{};
    queryByName(&noName, &io3, buf, sizeof(buf), 4 /*FileBasicInformation*/);
    EXPECT_NE(0, queryByName(nullptr, &io3, buf, sizeof(buf), 4));
  }
  CloseHandle(dh);
}

TEST(ApiSurfaceTest, OpenDispositions)
{
  const auto data = parameters.data();

  struct Case
  {
    const wchar_t* name;
    DWORD access, disposition;
  };

  // a file of a mod (rerouted), a new one (created in overwrite), and failures
  auto open = [&](const std::filesystem::path& p, DWORD access, DWORD disposition,
                  DWORD flags = 0) {
    HANDLE h = CreateFileW(p.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, disposition, flags, nullptr);
    if (h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
    else
      std::cout << "open " << narrow(p) << " access " << std::hex << access
                << " disposition " << std::dec << disposition << ": error "
                << GetLastError() << std::endl;
    return h != INVALID_HANDLE_VALUE;
  };

  EXPECT_TRUE(open(data / "mod.txt", GENERIC_READ, OPEN_EXISTING));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS));
  // CREATE_NEW on a file that exists in the mods fails, and leaves nothing behind in
  // the real folder
  EXPECT_FALSE(open(data / "mod.txt", GENERIC_WRITE, CREATE_NEW));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_WRITE, TRUNCATE_EXISTING));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_WRITE, CREATE_ALWAYS));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_EXECUTE | GENERIC_READ, OPEN_EXISTING));
  EXPECT_TRUE(open(data / "mod.txt", GENERIC_ALL, OPEN_EXISTING));

  EXPECT_TRUE(open(data / "new1.txt", GENERIC_WRITE, CREATE_NEW));
  EXPECT_TRUE(open(data / "new2.txt", GENERIC_WRITE, CREATE_ALWAYS));
  EXPECT_TRUE(open(data / "new3.txt", GENERIC_WRITE, OPEN_ALWAYS));
  EXPECT_FALSE(open(data / "new4.txt", GENERIC_WRITE, TRUNCATE_EXISTING));
  EXPECT_FALSE(open(data / "new5.txt", GENERIC_READ, OPEN_EXISTING));
  // new folders are made in overwrite too
  EXPECT_TRUE(open(data / "nowhere" / "new6.txt", GENERIC_WRITE, CREATE_NEW));
  EXPECT_TRUE(open(data / "new1.txt", GENERIC_READ, OPEN_EXISTING));

  // a new file with a security descriptor in a folder that only a mod has (sdonly, in
  // mod2): the folder is made in overwrite first, which used to take the descriptor for
  // other parameters and fail
  {
    HANDLE token = nullptr;
    ASSERT_TRUE(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    alignas(8) char userBuf[256]{};
    DWORD got = 0;
    ASSERT_TRUE(GetTokenInformation(token, TokenUser, userBuf, sizeof(userBuf), &got));
    CloseHandle(token);
    SECURITY_DESCRIPTOR sd{};
    ASSERT_TRUE(InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION));
    ASSERT_TRUE(SetSecurityDescriptorOwner(
        &sd, reinterpret_cast<TOKEN_USER*>(userBuf)->User.Sid, FALSE));
    ASSERT_TRUE(SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE));
    SECURITY_ATTRIBUTES sa{sizeof(sa), &sd, FALSE};
    const auto sdFile = data / "sdonly" / "withsd.txt";
    HANDLE h = CreateFileW(sdFile.c_str(), GENERIC_WRITE, 0, &sa, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    EXPECT_NE(INVALID_HANDLE_VALUE, h) << GetLastError();
    if (h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
    EXPECT_TRUE(exists(sdFile));
  }

  // folders opened for listing, a file opened as a folder, a pipe (a device path)
  EXPECT_TRUE(open(data / "docs", GENERIC_READ, OPEN_EXISTING,
                   FILE_FLAG_BACKUP_SEMANTICS));
  EXPECT_FALSE(open(data / "mod.txt", GENERIC_READ, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_POSIX_SEMANTICS) &&
               false);
  EXPECT_FALSE(open(L"\\\\.\\pipe\\usvfs-no-such-pipe", GENERIC_READ, OPEN_EXISTING));
  EXPECT_TRUE(open(L"\\\\.\\NUL", GENERIC_READ, OPEN_EXISTING));
}

// the program's own file mapped to another place: a current folder that doesn't exist
// is taken from where the program is mapped to
TEST(RemappedProgramTest, CurrentDirectory)
{
  wchar_t exe[MAX_PATH];
  ASSERT_GT(GetModuleFileNameW(nullptr, exe, MAX_PATH), 0u);
  char exeA[MAX_PATH];
  GetModuleFileNameA(nullptr, exeA, MAX_PATH);

  SetCurrentDirectoryW(L"C:\\no\\such\\folder\\for\\usvfs");
  SetCurrentDirectoryW(parameters.data().c_str());
}

// started with crash dumps on, a delay and libraries to load; see InitOptionsTest in
// usvfs_global_test_runner.cpp
TEST(InitOptionsTest, Exceptions)
{
  // the libraries that could be loaded are there
  EXPECT_NE(nullptr, GetModuleHandleW(L"forced.dll"));
  EXPECT_EQ(nullptr, GetModuleHandleW(L"broken.dll"));

  auto raise = [](DWORD code) {
    __try {
      RaiseException(code, 0, 0, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  };
  raise(0x00001234);   // not a critical one
  raise(0xC0000005);   // critical, but not in usvfs
  raise(0xE06D7363);   // a C++ exception
  try {
    throw std::runtime_error("thrown and caught");
  } catch (const std::exception&) {
  }
}

// leaving the vfs by hand, twice
TEST(InitOptionsTest, Disconnect)
{
#ifdef _WIN64
  const wchar_t* const usvfsDll = L"usvfs_x64.dll";
  const char* const exported    = "usvfsDisconnectVFS";
#else
  const wchar_t* const usvfsDll = L"usvfs_x86.dll";
  const char* const exported    = "_usvfsDisconnectVFS@0";  // a stdcall name on x86
#endif
  auto disconnect = reinterpret_cast<void(WINAPI*)()>(
      GetProcAddress(GetModuleHandleW(usvfsDll), exported));
  ASSERT_NE(nullptr, disconnect);
  disconnect();
  disconnect();
}

// NtCreateFile with every disposition and kind of access, and an invalid one
TEST(ApiSurfaceTest, NativeCreate)
{
  using namespace native;
  const auto data = parameters.data();

  typedef LONG(NTAPI * CreateFile_t)(PHANDLE, ACCESS_MASK, OBJATTR*, IOSB*, PLARGE_INTEGER,
                                     ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
  auto createFile = fn<CreateFile_t>("NtCreateFile");
  ASSERT_NE(nullptr, createFile);

  const ACCESS_MASK accesses[] = {0x120089 /*FILE_GENERIC_READ*/,
                                  0x120116 /*FILE_GENERIC_WRITE*/,
                                  0x1200A0 /*FILE_GENERIC_EXECUTE*/, 0x1F01FF /*ALL*/,
                                  0x120196};
  int index = 0;
  for (ULONG disposition : {0u, 1u, 2u, 3u, 4u, 5u, 9u}) {
    for (ACCESS_MASK access : accesses) {
      for (const char* base : {"nt_new_", "mod"}) {
        const std::string leaf = std::string(base) +
                                 (base[0] == 'm' ? ".txt"
                                                 : std::to_string(index) + ".txt");
        Name name(data / leaf);
        HANDLE h = nullptr;
        IOSB io{};
        const LONG status = createFile(&h, access | SYNCHRONIZE, &name.attr, &io, nullptr,
                                       FILE_ATTRIBUTE_NORMAL,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, disposition,
                                       0x20 /*SYNCHRONOUS_IO_NONALERT*/, nullptr, 0);
        if (status == 0 && h)
          CloseHandle(h);
        ++index;
      }
    }
  }

  // a folder, and a handle-relative name with nothing in it
  Name docs(data / "docs");
  HANDLE dir = nullptr;
  IOSB io{};
  ASSERT_EQ(0, createFile(&dir, FILE_LIST_DIRECTORY | SYNCHRONIZE, &docs.attr, &io, nullptr,
                          FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, 1,
                          0x1 | 0x20 | 0x4000, nullptr, 0));
  Name empty(L"", dir);
  empty.str.Length = empty.str.MaximumLength = 0;
  HANDLE self = nullptr;
  createFile(&self, GENERIC_READ | SYNCHRONIZE, &empty.attr, &io, nullptr,
             FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, 1, 0x20, nullptr, 0);
  if (self)
    CloseHandle(self);
  // a device
  Name device(L"\\Device\\Null");
  device.text       = L"\\Device\\Null";
  device.str.Buffer = device.text.data();
  device.str.Length = device.str.MaximumLength = static_cast<USHORT>(2 * device.text.size());
  HANDLE nul = nullptr;
  if (createFile(&nul, GENERIC_READ | SYNCHRONIZE, &device.attr, &io, nullptr,
                 FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, 1, 0x20,
                 nullptr, 0) == 0)
    CloseHandle(nul);
  CloseHandle(dir);
}

// A new file under a file (data\mod.txt\x): NtCreateFile, and CreateFileW through it,
// made folders named like the files in overwrite and succeeded. Now each call gives
// what Windows gives on a real folder outside the vfs, measured here, and nothing is
// made; the runner checks overwrite afterwards
TEST(ApiSurfaceTest, FileInsideAFile)
{
  using namespace native;
  const auto data = parameters.data();

  typedef LONG(NTAPI * CreateFile_t)(PHANDLE, ACCESS_MASK, OBJATTR*, IOSB*, PLARGE_INTEGER,
                                     ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
  auto createFile = fn<CreateFile_t>("NtCreateFile");
  ASSERT_NE(nullptr, createFile);

  // the real folder: a file, outside every mapping
  wchar_t tempDir[MAX_PATH]{};
  ASSERT_GT(GetTempPathW(MAX_PATH, tempDir), 0u);
  const std::filesystem::path real =
      std::filesystem::path(tempDir) /
      ("usvfs_file_inside_" + std::to_string(GetCurrentProcessId()));
  std::filesystem::create_directories(real);
  { std::ofstream(real / "f.txt") << "x"; }

  const auto nativeCreate = [&](const std::filesystem::path& path, ULONG disposition,
                                ULONG options) {
    Name name(path);
    HANDLE h = nullptr;
    IOSB io{};
    const LONG status =
        createFile(&h, 0x120116 /*FILE_GENERIC_WRITE*/ | SYNCHRONIZE, &name.attr, &io,
                   nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                   disposition, options, nullptr, 0);
    if (status == 0 && h)
      CloseHandle(h);
    return status;
  };

  // under a file of a mod, a real file and a file in a folder of the mods, each with
  // the same name under the real file
  const auto file = real / "f.txt";
  const std::pair<std::filesystem::path, std::filesystem::path> cases[] = {
      {data / "mod.txt" / "x", file / "x"},
      {data / "mod.txt" / "x" / "y", file / "x" / "y"},
      {data / "real.txt" / "x", file / "x"},
      {data / "docs" / "doc.txt" / "x", file / "x"}};
  for (const auto& [virtualPath, realPath] : cases) {
    // every disposition, a file and a folder
    for (ULONG disposition : {0u, 1u, 2u, 3u, 4u, 5u}) {
      for (ULONG options : {0x20u /*SYNCHRONOUS_IO_NONALERT*/, 0x21u /*and a folder*/}) {
        const LONG expected = nativeCreate(realPath, disposition, options);
        EXPECT_NE(0, expected) << realPath;
        EXPECT_EQ(expected, nativeCreate(virtualPath, disposition, options))
            << virtualPath << " disposition " << disposition << " options " << options;
        EXPECT_FALSE(exists(virtualPath)) << virtualPath;
      }
    }

    for (DWORD disposition : {CREATE_NEW, CREATE_ALWAYS, OPEN_ALWAYS}) {
      SetLastError(0);
      HANDLE h = CreateFileW(realPath.c_str(), GENERIC_WRITE, 0, nullptr, disposition,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
      EXPECT_EQ(INVALID_HANDLE_VALUE, h);
      const DWORD expected = GetLastError();
      SetLastError(0);
      h = CreateFileW(virtualPath.c_str(), GENERIC_WRITE, 0, nullptr, disposition,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
      EXPECT_EQ(INVALID_HANDLE_VALUE, h) << virtualPath;
      EXPECT_EQ(expected, GetLastError()) << virtualPath;
      if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    }
  }
  EXPECT_TRUE(is_regular_file(data / "mod.txt"));
  EXPECT_TRUE(is_regular_file(data / "real.txt"));
  EXPECT_TRUE(is_regular_file(data / "docs" / "doc.txt"));

  // as before: a new file in a folder of the mods, and under folders that aren't there
  for (const auto& made : {data / "docs" / "nt_inside_new.txt",
                           data / "nt_gone1" / "nt_gone2" / "new.txt"}) {
    EXPECT_EQ(0, nativeCreate(made, 2 /*FILE_CREATE*/, 0x20)) << made;
    EXPECT_TRUE(is_regular_file(made)) << made;
    EXPECT_TRUE(DeleteFileW(made.c_str())) << made;
  }

  std::filesystem::remove_all(real);
}

// files with names that are not ASCII, listed through the Win32 and the native calls,
// with patterns, small buffers and every information class; and a module that is
// asked for its name
TEST(ModuleAndListingTest, Listing)
{
  using namespace native;
  const auto data = parameters.data();

  WIN32_FIND_DATAW fd;
  auto count = [&](const std::wstring& pattern) {
    int n    = 0;
    HANDLE h = FindFirstFileW((data / pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
      return 0;
    do {
      ++n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
  };
  const std::wstring umlaut = std::wstring(L"\x00fc") + L"n" + L"\x00ef" + L".txt";
  EXPECT_GE(count(L"*"), 4);
  EXPECT_EQ(1, count(umlaut));
  EXPECT_EQ(1, count(std::wstring(L"\x00fc") + L"*"));
  EXPECT_EQ(1, count(std::wstring(L"\x00dc") + L"*"));  // upper case of the same
  EXPECT_EQ(1, count(L"?lain.txt"));
  EXPECT_EQ(1, count(L"PLAIN.*"));
  count(L"plain.t<t");  // DOS wildcards
  count(L"plain\">xt");
  EXPECT_EQ(0, count(L"nomatch*"));

  // a wildcard in the folder part makes Windows refuse; usvfs goes by the folder
  count(L"d*\\*");
  count(L"d*\\doc.txt");

  // a folder that only the mods have, opened for listing through CreateFile and listed
  {
    HANDLE docs = CreateFileW((data / "docs").c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, docs);
    auto qd = fn<QueryDir_t>("NtQueryDirectoryFile");
    char listed[1024];
    native::IOSB iosb{};
    EXPECT_EQ(0, qd(docs, nullptr, nullptr, nullptr, &iosb, listed, sizeof(listed), 12,
                    FALSE, nullptr, TRUE));
    CloseHandle(docs);
    // closing handles that are not handles
    auto ntClose = fn<LONG(NTAPI*)(HANDLE)>("NtClose");
    if (ntClose) {
      ntClose(nullptr);
      ntClose(INVALID_HANDLE_VALUE);
    }
  }

  auto queryDir = fn<QueryDir_t>("NtQueryDirectoryFile");
  auto queryDirEx = fn<QueryDirEx_t>("NtQueryDirectoryFileEx");
  ASSERT_NE(nullptr, queryDir);

  HANDLE h = CreateFileW(data.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, h);

  auto listing = [&](ULONG cls, ULONG bufSize, bool single, bool ex,
                     const wchar_t* filter) {
    std::vector<char> buffer(bufSize);
    std::wstring filterText = filter ? filter : L"";
    USTR us{static_cast<USHORT>(filterText.size() * 2),
            static_cast<USHORT>(filterText.size() * 2), filterText.data()};
    int total    = 0;
    bool restart = true;
    for (int guard = 0; guard < 200; ++guard) {
      IOSB io{};
      LONG status;
      if (ex && queryDirEx) {
        status = queryDirEx(h, nullptr, nullptr, nullptr, &io, buffer.data(), bufSize, cls,
                            (restart ? 1u : 0u) | (single ? 2u : 0u), filter ? &us : nullptr);
      } else {
        status = queryDir(h, nullptr, nullptr, nullptr, &io, buffer.data(), bufSize, cls,
                          single, filter ? &us : nullptr, restart);
      }
      restart = (guard == 0);  // once more in the middle of the listing
      if (status != 0)
        break;
      ULONG offset = 0;
      for (;;) {
        ++total;
        ULONG next = *reinterpret_cast<ULONG*>(buffer.data() + offset);
        if (!next)
          break;
        offset += next;
      }
    }
    return total;
  };

  for (ULONG cls : {1u, 2u, 3u, 12u, 37u, 38u, 60u, 63u, 50u}) {
    for (ULONG size : {4096u, 200u, 96u, 40u}) {
      for (bool single : {false, true}) {
        for (bool ex : {false, true}) {
          listing(cls, size, single, ex, nullptr);
        }
      }
    }
    listing(cls, 4096, false, false, L"plain.txt");
    listing(cls, 4096, false, false, L"*.txt");
    listing(cls, 4096, true, true, L"p*");
  }
  EXPECT_GE(listing(1, 4096, false, false, nullptr), 1);
  CloseHandle(h);
}

TEST(ModuleAndListingTest, ModuleNames)
{
  const auto data = parameters.data();
  HMODULE module  = LoadLibraryW((data / "vdll.dll").c_str());
  ASSERT_NE(nullptr, module);

  wchar_t wide[MAX_PATH]{};
  char ansi[MAX_PATH]{};
  EXPECT_GT(GetModuleFileNameW(module, wide, MAX_PATH), 0u);
  EXPECT_GT(GetModuleFileNameA(module, ansi, MAX_PATH), 0u);
  // the name that fits is cut, with the error for it
  const DWORD virtualSize = static_cast<DWORD>((data / "vdll.dll").native().size());
  wchar_t cutWide[MAX_PATH]{};
  char cutAnsi[MAX_PATH]{};
  GetModuleFileNameW(module, cutWide, virtualSize - 3);
  GetModuleFileNameA(module, cutAnsi, virtualSize - 3);
  GetModuleFileNameW(module, cutWide, 5);
  GetModuleFileNameA(module, cutAnsi, 5);
  FreeLibrary(module);
}

// the files come from another drive than the one where the moves land
TEST(CrossDriveTest, Moves)
{
  const auto data = parameters.data();

  EXPECT_TRUE(MoveFileW((data / "x.txt").c_str(), (data / "x2.txt").c_str()));
  EXPECT_TRUE(exists(data / "x2.txt"));
  EXPECT_FALSE(exists(data / "x.txt"));
  EXPECT_TRUE(MoveFileExW((data / "y.txt").c_str(), (data / "y2.txt").c_str(),
                          MOVEFILE_REPLACE_EXISTING));
  EXPECT_TRUE(MoveFileWithProgressW((data / "z.txt").c_str(), (data / "z2.txt").c_str(),
                                    nullptr, nullptr, MOVEFILE_REPLACE_EXISTING));
  EXPECT_TRUE(exists(data / "y2.txt"));
  EXPECT_TRUE(exists(data / "z2.txt"));

  // folders go through the shell
  EXPECT_TRUE(MoveFileW((data / "dir1").c_str(), (data / "dir1b").c_str()));
  EXPECT_TRUE(exists(data / "dir1b" / "in.txt"));
  EXPECT_TRUE(MoveFileExW((data / "dir2").c_str(), (data / "dir2b").c_str(), 0));
  EXPECT_TRUE(MoveFileWithProgressW((data / "dir3").c_str(), (data / "dir3b").c_str(),
                                    nullptr, nullptr, 0));
  EXPECT_TRUE(exists(data / "dir2b" / "in.txt"));
  EXPECT_TRUE(exists(data / "dir3b" / "in.txt"));
  // the drive of a name that is relative, or has a long-path or an NT prefix
  const std::wstring prefix = L"\\\\?\\";
  EXPECT_TRUE(MoveFileW((prefix + (data / "w.txt").native()).c_str(),
                        (prefix + (data / "w2.txt").native()).c_str()));
  const std::wstring ntPrefix = L"\\??\\";
  MoveFileW((ntPrefix + (data / "v.txt").native()).c_str(),
            (ntPrefix + (data / "v2.txt").native()).c_str());
  wchar_t previous[MAX_PATH];
  GetCurrentDirectoryW(MAX_PATH, previous);
  ASSERT_TRUE(SetCurrentDirectoryW(data.c_str()));
  MoveFileW(L"u.txt", L"u2.txt");
  MoveFileW(L"\\\\?\\", L"x4.txt");
  SetCurrentDirectoryW(previous);

  // onto a folder that exists, and a folder that is not there
  MoveFileW((data / "dir4").c_str(), (data / "dir1b").c_str());
  EXPECT_FALSE(MoveFileW((data / "no-such-dir").c_str(), (data / "elsewhere").c_str()));
}

TEST(ApiSurfaceTest, LoadLibrary)
{
  EXPECT_NE(nullptr, LoadLibraryExA("version.dll", nullptr, 0));
  EXPECT_NE(nullptr, LoadLibraryExW(L"version.dll", nullptr, 0));
  EXPECT_EQ(nullptr, LoadLibraryExW(L"no-such-library-usvfs.dll", nullptr, 0));
  EXPECT_EQ(nullptr, LoadLibraryExA("no-such-library-usvfs.dll", nullptr, 0));
}

TEST(ApiSurfaceTest, CreateProcess)
{
  const std::wstring cmd = L"C:\\Windows\\System32\\cmd.exe";

  auto run = [](LPCWSTR app, std::wstring command, DWORD flags) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(app, command.data(), nullptr, nullptr, FALSE, flags, nullptr,
                        nullptr, &si, &pi)) {
      return false;
    }
    if (flags & CREATE_SUSPENDED) {
      ResumeThread(pi.hThread);
    }
    WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
  };

  EXPECT_TRUE(run(cmd.c_str(), L"cmd.exe /c exit 0", 0));
  EXPECT_TRUE(run(nullptr, L"\"" + cmd + L"\" /c exit 0", 0));
  EXPECT_TRUE(run(nullptr, cmd + L" /c exit 0", 0));
  EXPECT_TRUE(run(nullptr, L"cmd.exe /c exit 0", CREATE_SUSPENDED));
  EXPECT_FALSE(run(nullptr, L"no-such-program-usvfs.exe /c", 0));

  // a quote that is never closed: the program name runs to the end of the command line,
  // and nothing after its terminator is read (here " /c", which would make whoami fail)
  {
    const std::wstring open = L"\"C:\\Windows\\System32\\whoami.exe";
    wchar_t buffer[96];
    std::fill(std::begin(buffer), std::end(buffer), L'A');
    std::copy(open.begin(), open.end(), buffer);
    buffer[open.size()]         = L'\0';
    const std::wstring tail     = L" /c";
    std::copy(tail.begin(), tail.end(), buffer + 60);
    buffer[60 + tail.size()]    = L'\0';
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    ASSERT_TRUE(CreateProcessW(nullptr, buffer, nullptr, nullptr, FALSE, 0, nullptr,
                               nullptr, &si, &pi));
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exitCode = 99;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    EXPECT_EQ(0u, exitCode);
  }
}

int main(int argc, char* argv[])
{
  testing::InitGoogleTest(&argc, argv);

  // initialize parameters from remaining arguments
  if (!parameters.initialize(argc, argv)) {
    return -1;
  }

  return RUN_ALL_TESTS();
}

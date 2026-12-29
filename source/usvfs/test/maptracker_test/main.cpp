// The path bookkeeping of the hooks (maptracker.h), called directly: the trackers of
// deleted files and of "fake" folders (made only so that a new file of the virtual
// tree has somewhere to go), and the rarer ways of rerouting a path. The hooks reach
// these states only after long sequences of calls, or never with some arguments.
#include "pch.h"

#include <test_helpers.h>

#include <filesystem>
#include <fstream>

#include <hookcontext.h>
#include <logging.h>
#include <maptracker.h>
#include <shmlogger.h>
#include <usvfs.h>

#include <gtest/gtest.h>

#include <spdlog/sinks/null_sink.h>
#include <spdlog/spdlog.h>

#include <sddl.h>

namespace usvfs
{
MapTracker k32DeleteTracker;
MapTracker k32FakeDirTracker;
}  // namespace usvfs

namespace sfs = std::filesystem;
namespace ush = usvfs::shared;

using usvfs::HookCallContext;
using usvfs::HookContext;
using usvfs::k32DeleteTracker;
using usvfs::k32FakeDirTracker;
using usvfs::RerouteW;

namespace
{

std::string utf8(const std::wstring& s)
{
  return ush::string_cast<std::string>(s, ush::CodePage::UTF8);
}

class MapTrackerTest : public testing::Test
{
public:
  void SetUp() override
  {
    SHMLogger::create("usvfs");
    usvfsInitLogging();

    std::unique_ptr<usvfsParameters, decltype(&usvfsFreeParameters)> params{
        usvfsCreateParameters(), &usvfsFreeParameters};
    usvfsSetInstanceName(params.get(), "usvfs_maptracker_test");
    usvfsSetCrashDumpType(params.get(), CrashDumpsType::None);
    m_context.reset(usvfsCreateHookContext(*params, ::GetModuleHandle(nullptr)));

    wchar_t temp[MAX_PATH];
    ::GetTempPathW(MAX_PATH, temp);
    wchar_t full[MAX_PATH];
    ::GetLongPathNameW(temp, full, MAX_PATH);
    m_real    = sfs::path(full) / L"usvfs_maptracker_test";
    m_virtual = sfs::path(full) / L"usvfs_maptracker_virtual";
    sfs::remove_all(m_real);
    sfs::remove_all(m_virtual);
    sfs::create_directories(m_real);
  }

  void TearDown() override
  {
    m_context.reset();
    SHMLogger::free();
    std::error_code ec;
    sfs::remove_all(m_real, ec);
  }

  HookContext::Ptr writing()
  {
    return HookContext::Ptr(m_context.get(), [](HookContext*) {});
  }

  HookContext::ConstPtr reading()
  {
    return HookContext::ConstPtr(m_context.get(), [](const HookContext*) {});
  }

  // a folder of the virtual tree that new files are created in
  void createTarget(const sfs::path& at, const std::wstring& target)
  {
    m_context->redirectionTable().addDirectory(
        at.wstring(), usvfs::RedirectionDataLocal(utf8(target) + "\\"),
        ush::FLAG_DIRECTORY | ush::FLAG_CREATETARGET);
  }

  void mapFile(const sfs::path& at, const sfs::path& target)
  {
    m_context->redirectionTable().addFile(
        at.wstring(), usvfs::RedirectionDataLocal(utf8(target.wstring())));
  }

  std::unique_ptr<HookContext> m_context;
  sfs::path m_real;
  sfs::path m_virtual;
};

TEST(MapTrackerAlone, KeepsAndForgetsPaths)
{
  usvfs::MapTracker tracker;
  tracker.insert(L"", L"x");
  EXPECT_FALSE(tracker.contains(L""));
  EXPECT_FALSE(tracker.erase(L""));
  tracker.insert(L"a", L"b");
  EXPECT_TRUE(tracker.contains(L"a"));
  EXPECT_EQ(L"b", tracker.lookup(L"a"));
  EXPECT_TRUE(tracker.erase(L"a"));
  EXPECT_FALSE(tracker.contains(L"a"));
}

TEST_F(MapTrackerTest, AFakeFolderThatIsCreatedStopsBeingFake)
{
  createTarget(m_virtual, m_real.wstring());
  HookCallContext call;
  RerouteW reroute = RerouteW::createNew(
      reading(), call, (m_virtual / L"outer" / L"inner").c_str(), true);
  ASSERT_TRUE(reroute.wasRerouted());
  const sfs::path made = reroute.fileName();
  // the parent was made so that the call has somewhere to create the folder
  ASSERT_TRUE(k32FakeDirTracker.contains(made.parent_path().wstring()));
  sfs::create_directories(made);
  k32FakeDirTracker.insert(made.wstring(), std::wstring());

  reroute.insertMapping(writing(), true);
  EXPECT_FALSE(k32FakeDirTracker.contains(made.wstring()));
  EXPECT_FALSE(k32FakeDirTracker.contains(made.parent_path().wstring()));
}

TEST_F(MapTrackerTest, DeletingTheLastFileRemovesTheFakeFolders)
{
  const sfs::path outer = m_real / L"outer";
  const sfs::path inner = outer / L"inner";
  sfs::create_directories(inner);
  mapFile(m_virtual / L"f.txt", inner / L"f.txt");
  k32FakeDirTracker.insert(outer.wstring(), std::wstring());
  k32FakeDirTracker.insert(inner.wstring(), std::wstring());

  HookCallContext call;
  RerouteW reroute =
      RerouteW::create(reading(), call, (m_virtual / L"f.txt").c_str());
  ASSERT_TRUE(reroute.wasRerouted());
  reroute.removeMapping(reading());
  EXPECT_FALSE(sfs::exists(outer));
  EXPECT_FALSE(k32FakeDirTracker.contains(outer.wstring()));
  k32DeleteTracker.erase((m_virtual / L"f.txt").wstring());
}

TEST_F(MapTrackerTest, AFakeFolderWithAnotherFileStays)
{
  const sfs::path outer = m_real / L"outer";
  const sfs::path inner = outer / L"inner";
  sfs::create_directories(inner);
  std::ofstream(inner / L"other.txt") << "x";
  mapFile(m_virtual / L"f.txt", inner / L"f.txt");
  k32FakeDirTracker.insert(outer.wstring(), std::wstring());
  k32FakeDirTracker.insert(inner.wstring(), std::wstring());

  HookCallContext call;
  RerouteW reroute =
      RerouteW::create(reading(), call, (m_virtual / L"f.txt").c_str());
  reroute.removeMapping(reading());
  EXPECT_TRUE(sfs::exists(inner / L"other.txt"));
  EXPECT_TRUE(k32FakeDirTracker.contains(inner.wstring()));
  k32FakeDirTracker.erase(outer.wstring());
  k32FakeDirTracker.erase(inner.wstring());
  k32DeleteTracker.erase((m_virtual / L"f.txt").wstring());
}

TEST_F(MapTrackerTest, AFakeFolderThatCannotBeRemovedIsKept)
{
  const sfs::path inner = m_real / L"held";
  sfs::create_directories(inner);
  mapFile(m_virtual / L"f.txt", inner / L"f.txt");
  k32FakeDirTracker.insert(inner.wstring(), std::wstring());
  // open without sharing the right to delete it
  HANDLE held = ::CreateFileW(inner.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                              nullptr);
  ASSERT_NE(INVALID_HANDLE_VALUE, held);

  HookCallContext call;
  RerouteW reroute =
      RerouteW::create(reading(), call, (m_virtual / L"f.txt").c_str());
  reroute.removeMapping(reading());
  ::CloseHandle(held);
  EXPECT_TRUE(sfs::exists(inner));
  EXPECT_TRUE(k32FakeDirTracker.contains(inner.wstring()));
  k32FakeDirTracker.erase(inner.wstring());
  k32DeleteTracker.erase((m_virtual / L"f.txt").wstring());
}

TEST_F(MapTrackerTest, RemovingAFileDeletedBeforeHasNoNode)
{
  const std::wstring path = (m_virtual / L"gone.txt").wstring();
  k32DeleteTracker.insert(path, (m_real / L"gone.txt").wstring());
  HookCallContext call;
  RerouteW reroute = RerouteW::create(reading(), call, path.c_str());
  ASSERT_TRUE(reroute.wasRerouted());
  EXPECT_FALSE(reroute.foundFileNode());
  reroute.removeMapping(reading());
  EXPECT_TRUE(k32DeleteTracker.contains(path));
  k32DeleteTracker.erase(path);
}

// the folder above a virtual file has no real one of its own: it keeps its path
TEST_F(MapTrackerTest, AFolderOnlyTheTreeHasKeepsItsPath)
{
  mapFile(m_virtual / L"only" / L"np.exe", m_real / L"np.exe");
  HookCallContext call;
  const std::wstring folder = (m_virtual / L"only").wstring();
  RerouteW reroute          = RerouteW::create(reading(), call, folder.c_str());
  EXPECT_TRUE(reroute.wasRerouted());
  EXPECT_FALSE(reroute.foundFileNode());
  EXPECT_EQ(0, _wcsicmp(folder.c_str(), reroute.fileName()));
}

TEST_F(MapTrackerTest, ADirectoryMappingNeedsBothPaths)
{
  EXPECT_FALSE(RerouteW::addDirectoryMapping(writing(), L"", L"x"));
  EXPECT_FALSE(RerouteW::addDirectoryMapping(writing(), L"x", L""));
  // nothing above these is in the tree, up to where a path has no parent left
  EXPECT_FALSE(RerouteW::addDirectoryMapping(writing(), L"Q:\\a\\b", L"Q:\\c\\d"));
}

TEST_F(MapTrackerTest, ADeletedFileIsCreatedAgainWhereItWas)
{
  const std::wstring path = (m_virtual / L"again").wstring();
  const std::wstring was  = (m_real / L"again").wstring();
  k32DeleteTracker.insert(path, was + L"\\");
  HookCallContext call;
  RerouteW reroute = RerouteW::createNew(reading(), call, path.c_str(), false);
  ASSERT_TRUE(reroute.wasRerouted());
  // no separator at the end, as the path asked for has none
  EXPECT_EQ(was, reroute.fileName());
  k32DeleteTracker.erase(path);
}

TEST_F(MapTrackerTest, AFolderThatCannotBeMadeStillReroutes)
{
  // the target of new files lies "inside" a file
  std::ofstream(m_real / L"file.txt") << "x";
  createTarget(m_virtual, (m_real / L"file.txt" / L"sub").wstring());
  HookCallContext call;
  RerouteW reroute =
      RerouteW::createNew(reading(), call, (m_virtual / L"new.txt").c_str(), true);
  EXPECT_TRUE(reroute.wasRerouted());
  EXPECT_TRUE(sfs::is_regular_file(m_real / L"file.txt"));
}

// the folder a new file needs can't be made: on a drive that isn't there, with a name
// Windows refuses, and where no new folder is allowed. The path is rerouted all the
// same, and Windows gives its own error for the call
TEST_F(MapTrackerTest, AFakeFolderThatCannotBeMadeIsLogged)
{
  const DWORD used = ::GetLogicalDrives();
  wchar_t letter   = L'Q';
  while (letter < L'Z' && (used & (1u << (letter - L'A'))) != 0) {
    ++letter;
  }
  const sfs::path locked = m_real / L"locked";
  sfs::create_directories(locked);
  const auto rights = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    ASSERT_TRUE(::ConvertStringSecurityDescriptorToSecurityDescriptorW(
        sddl, SDDL_REVISION_1, &sd, nullptr));
    ASSERT_TRUE(::SetFileSecurityW(locked.c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  // no folder may be made in it
  rights(L"D:P(D;;0x4;;;WD)(A;OICI;FA;;;WD)");

  const std::vector<std::pair<std::wstring, std::wstring>> targets = {
      {L"gone", std::wstring(1, letter) + L":\\none"},
      {L"refused", (m_real / L"bad<name" / L"sub").wstring()},
      {L"denied", (locked / L"sub").wstring()}};
  for (const auto& [name, target] : targets) {
    createTarget(m_virtual / name, target);
    HookCallContext call;
    RerouteW reroute = RerouteW::createNew(
        reading(), call, (m_virtual / name / L"new.txt").c_str(), true);
    EXPECT_TRUE(reroute.wasRerouted()) << utf8(name);
    EXPECT_EQ(target + L"\\new.txt", reroute.fileName());
    EXPECT_FALSE(k32FakeDirTracker.contains(target)) << utf8(name);
  }
  EXPECT_FALSE(sfs::exists(locked / L"sub"));
  rights(L"D:P(A;OICI;FA;;;WD)");
}

TEST_F(MapTrackerTest, APathThatIsNotAFileIsLeftAsItIs)
{
  HookCallContext call;
  RerouteW reroute = RerouteW::createNew(reading(), call, L"hid#device", true);
  EXPECT_FALSE(reroute.wasRerouted());
  EXPECT_STREQ(L"hid#device", reroute.fileName());
}

TEST_F(MapTrackerTest, CreatingOverAMappingToAFolderGoesToANewPlace)
{
  const sfs::path folder = m_real / L"folder";
  sfs::create_directories(folder);
  mapFile(m_virtual / L"entry", folder);
  HookCallContext call;
  usvfs::CreateRerouter rerouter;
  DWORD disposition = CREATE_ALWAYS;
  EXPECT_TRUE(rerouter.rerouteCreate(reading(), call,
                                     (m_virtual / L"entry").c_str(), disposition,
                                     GENERIC_WRITE, nullptr));
  // nothing in the tree takes new files, so the path stays the one asked for
  EXPECT_NE(folder.wstring(), rerouter.fileName());
}

TEST_F(MapTrackerTest, APathOnADriveThatIsNotThereIsNotUnderAFile)
{
  // a drive letter nothing uses: no folder above the path is in the tree or on disk, so
  // it is not under a file and Windows gets to give its own error
  const DWORD used = ::GetLogicalDrives();
  wchar_t letter   = L'Q';
  while (letter < L'Z' && (used & (1u << (letter - L'A'))) != 0) {
    ++letter;
  }
  const std::wstring path = std::wstring(1, letter) + L":\\none\\new.txt";
  HookCallContext call;
  bool underFile = false;
  RerouteW reroute =
      RerouteW::createOrNew(reading(), call, path.c_str(), false, nullptr, &underFile);
  EXPECT_FALSE(underFile);
  EXPECT_FALSE(reroute.wasRerouted());
  EXPECT_EQ(path, reroute.fileName());
}

}  // namespace

int main(int argc, char** argv)
{
  using namespace test;

  auto dllPath = path_of_usvfs_lib(platform_dependant_executable("usvfs", "dll"));
  ScopedLoadLibrary loadDll(dllPath.c_str());
  if (!loadDll) {
    std::wcerr << L"failed to load usvfs dll: " << dllPath.c_str() << L", "
               << ::GetLastError() << std::endl;
    return 1;
  }

  // the loggers of this program's copy of the headers
  spdlog::null_logger_mt("usvfs");
  spdlog::null_logger_mt("hooks");
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

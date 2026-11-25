#include <chrono>
#include <future>
#include <memory>
#include <thread>

#include <gtest/gtest.h>

#include <gtest_utils.h>
#include <test_helpers.h>
#include <usvfs.h>

#include "usvfs_global_test_fixture.h"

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

TEST_F(UsvfsGlobalTest, SkipFilesTest)
{
  SetUpOverwrite(true);

  usvfsAddSkipFileSuffix(L".skip");

  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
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

  for (int i = 0; i < 20; ++i) {
    auto result = std::make_shared<std::promise<int>>();
    auto done   = result->get_future();
    std::thread([this, result] {
      try {
        result->set_value(Run());
      } catch (...) {
        result->set_exception(std::current_exception());
      }
    }).detach();

    // a hang leaves the thread behind; the test process ends anyway
    ASSERT_EQ(std::future_status::ready, done.wait_for(std::chrono::seconds(30)))
        << "run " << i << " did not end, a usvfs lock was left taken";
    ASSERT_EQ(0, done.get()) << "run " << i;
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

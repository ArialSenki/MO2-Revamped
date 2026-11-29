#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/sinks/ringbuffer_sink.h>

#include "semaphore.h"
#include <shmlogger.h>
#include <windows_sane.h>

using namespace std::chrono_literals;

// HookContext::readAccess() and writeAccess() wait like this
static constexpr DWORD HookTimeout = 200;

// A thread that holds the lock longer than a few timeouts keeps it: nobody else
// may enter until it lets go. It used to be taken from it after about 800 ms
// while it was still inside, and two threads then ran in the hook context at
// once.
TEST(BenaphoreTest, LiveOwnerKeepsTheLock)
{
  RecursiveBenaphore lock;
  std::atomic<bool> held{false}, released{false};

  std::thread owner([&] {
    lock.wait(HookTimeout);
    held = true;
    std::this_thread::sleep_for(2s);
    released = true;
    lock.signal();
  });

  while (!held) {
    std::this_thread::yield();
  }

  lock.wait(HookTimeout);
  EXPECT_TRUE(released.load()) << "entered while the owner was still inside";
  lock.signal();

  owner.join();
}

// A thread that ended without letting go must not block everyone for good.
TEST(BenaphoreTest, DeadOwnerIsTakenOver)
{
  RecursiveBenaphore lock;

  std::thread owner([&] {
    lock.wait(HookTimeout);
  });
  owner.join();

  const auto start = std::chrono::steady_clock::now();
  lock.wait(HookTimeout);
  const auto waited = std::chrono::steady_clock::now() - start;
  lock.signal();

  EXPECT_LT(waited, 2s);
}

// after taking over from an ended owner, the lock still lets one thread in at a
// time
TEST(BenaphoreTest, StillOneAtATimeAfterADeadOwner)
{
  RecursiveBenaphore lock;

  std::thread owner([&] {
    lock.wait(HookTimeout);
    lock.wait(HookTimeout);
  });
  owner.join();

  lock.wait(HookTimeout);
  std::atomic<bool> entered{false};
  std::thread other([&] {
    lock.wait(HookTimeout);
    entered = true;
    lock.signal();
  });
  std::this_thread::sleep_for(500ms);
  EXPECT_FALSE(entered.load()) << "entered next to the thread that took over";
  lock.signal();
  other.join();
  EXPECT_TRUE(entered.load());

  // and nothing was left over: a fresh contender still has to wait
  lock.wait(HookTimeout);
  std::atomic<bool> second{false};
  std::thread third([&] {
    lock.wait(HookTimeout);
    second = true;
    lock.signal();
  });
  std::this_thread::sleep_for(300ms);
  EXPECT_FALSE(second.load());
  lock.signal();
  third.join();
}

// letting go of a lock nobody holds does nothing
TEST(BenaphoreTest, SignalWithoutWaitIsIgnored)
{
  RecursiveBenaphore lock;
  lock.signal();
  lock.wait(HookTimeout);
  lock.signal();
}

// The last resort: an owner that is still inside after 30 s (a warning after 5 s)
// is not waited for any longer. This one lets go after 32 s.
TEST(BenaphoreTest, OwnerThatNeverLetsGoIsGivenUpOn)
{
  RecursiveBenaphore lock;
  std::atomic<bool> held{false};

  std::thread owner([&] {
    lock.wait(HookTimeout);
    held = true;
    std::this_thread::sleep_for(32s);
    lock.signal();
  });

  while (!held) {
    std::this_thread::yield();
  }

  const auto start = std::chrono::steady_clock::now();
  lock.wait(HookTimeout);
  const auto waited = std::chrono::steady_clock::now() - start;
  lock.signal();
  owner.join();

  EXPECT_GE(waited, 29s);
  EXPECT_LT(waited, 32s);
}

// Giving up on a live owner leaves one line in the usvfs log, and writing it never
// waits for good: here the shared queue is full and nobody reads it (Mod Organizer
// busy or gone). The error line used to wait for room for ever, so the thread that
// had already waited 30 s hung there. Three threads give up at the same moment and
// only one line is written.
TEST(BenaphoreTest, GivingUpLeavesOneLineThatNeverBlocks)
{
  const std::string instance = "benaphore_test_" + std::to_string(::GetCurrentProcessId());
  SHMLogger& reader          = SHMLogger::create(instance.c_str());

  auto filler = std::make_shared<spdlog::logger>(
      "filler", std::make_shared<usvfs::sinks::shm_sink>(instance.c_str()));
  filler->set_level(spdlog::level::debug);
  for (size_t i = 0; i < SHMLogger::MESSAGE_COUNT; ++i) {
    filler->info("filler {}", i);
  }
  {
    message_queue_interop queue(boost::interprocess::open_only,
                                ("__shm_sink_" + instance).c_str());
    ASSERT_EQ(SHMLogger::MESSAGE_COUNT, queue.get_num_msg());
  }

  auto lines  = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64);
  auto logger = std::make_shared<spdlog::logger>(
      "usvfs", spdlog::sinks_init_list{
                   lines, std::make_shared<usvfs::sinks::shm_sink>(instance.c_str())});
  logger->set_level(spdlog::level::debug);
  auto previous = spdlog::get("usvfs");
  spdlog::drop("usvfs");
  spdlog::register_logger(logger);

  RecursiveBenaphore lock;
  std::atomic<bool> held{false}, ownerLeft{false};
  std::thread owner([&] {
    lock.wait(HookTimeout);
    held = true;
    std::this_thread::sleep_for(34s);
    ownerLeft = true;
    lock.signal();
  });
  while (!held) {
    std::this_thread::yield();
  }

  std::atomic<int> done{0}, enteredBeside{0};
  std::atomic<long long> longest{0};
  std::vector<std::thread> waiters;
  for (int t = 0; t < 3; ++t) {
    waiters.emplace_back([&] {
      const auto start = std::chrono::steady_clock::now();
      lock.wait(HookTimeout);
      const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - start)
                               .count();
      if (!ownerLeft) {
        ++enteredBeside;
      }
      long long seen = longest.load();
      while (ms > seen && !longest.compare_exchange_weak(seen, ms)) {
      }
      lock.signal();
      ++done;
    });
  }

  // the old code hung here for good; don't hang the whole test run with it
  const auto deadline = std::chrono::steady_clock::now() + 33s;
  while (done < 3 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(50ms);
  }
  if (done < 3) {
    ADD_FAILURE() << "a thread that gave up on the owner hung writing its line";
    std::fflush(nullptr);
    ::TerminateProcess(::GetCurrentProcess(), 3);
  }
  for (auto& w : waiters) {
    w.join();
  }
  owner.join();

  EXPECT_EQ(3, enteredBeside.load()) << "the owner was still inside";
  EXPECT_LT(longest.load(), 31500) << "milliseconds the slowest one waited";

  int givingUp = 0;
  for (const std::string& line : lines->last_formatted()) {
    if (line.find("going in anyway") != std::string::npos) {
      ++givingUp;
    }
  }
  EXPECT_EQ(1, givingUp);

  // the queue is still sound: the filler lines come out, and no more
  char buffer[SHMLogger::MESSAGE_SIZE + 1];
  size_t read = 0;
  while (reader.tryGet(buffer, sizeof(buffer))) {
    ++read;
  }
  EXPECT_EQ(SHMLogger::MESSAGE_COUNT, read);

  spdlog::drop("usvfs");
  spdlog::register_logger(previous);
  SHMLogger::free();
}

TEST(BenaphoreTest, SameThreadCanEnterAgain)
{
  RecursiveBenaphore lock;
  lock.wait(HookTimeout);
  lock.wait(HookTimeout);
  lock.signal();

  std::atomic<bool> entered{false};
  std::thread other([&] {
    lock.wait(HookTimeout);
    entered = true;
    lock.signal();
  });

  std::this_thread::sleep_for(300ms);
  EXPECT_FALSE(entered.load()) << "entered while the first thread still held it once";

  lock.signal();
  other.join();
  EXPECT_TRUE(entered.load());
}

// Many threads with long turns, as when a game lists big folders from several
// threads: there is never more than one inside.
TEST(BenaphoreTest, OneThreadAtATimeUnderLoad)
{
  RecursiveBenaphore lock;
  std::atomic<int> inside{0}, maxInside{0};

  std::vector<std::thread> threads;
  for (int t = 0; t < 12; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < 6; ++i) {
        lock.wait(HookTimeout);
        const int now = ++inside;
        int seen      = maxInside.load();
        while (now > seen && !maxInside.compare_exchange_weak(seen, now)) {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60 + (t * 7 + i * 13) % 60));
        --inside;
        lock.signal();
      }
    });
  }
  for (auto& t : threads) {
    t.join();
  }

  EXPECT_EQ(1, maxInside.load());
}

// Several threads waiting on an owner that ended: their timeouts come on the same
// tick, and each of them used to take over, giving back the share of the one before;
// several then ran inside at once. Only one takes over now.
TEST(BenaphoreTest, OneTakesOverFromADeadOwner)
{
  for (int round = 0; round < 5; ++round) {
    RecursiveBenaphore lock;
    std::thread owner([&] {
      lock.wait(HookTimeout);
    });
    owner.join();

    std::atomic<int> inside{0}, maxInside{0}, done{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
      threads.emplace_back([&] {
        lock.wait(HookTimeout);
        const int now = ++inside;
        int seen      = maxInside.load();
        while (now > seen && !maxInside.compare_exchange_weak(seen, now)) {
        }
        std::this_thread::sleep_for(30ms);
        --inside;
        ++done;
        lock.signal();
      });
    }
    for (auto& t : threads) {
      t.join();
    }

    EXPECT_EQ(1, maxInside.load()) << "round " << round;
    EXPECT_EQ(8, done.load());
  }
}

// A thread killed between taking the lock and writing its id (a waiter that got the
// semaphore in the kernel, say) leaves the owner at 0 and the counter taken
struct BenaphoreTestAccess
{
  static void killedBeforeItsId(RecursiveBenaphore& lock)
  {
    lock.m_Counter   = 1;
    lock.m_OwnerId   = 0;
    lock.m_Recursion = 0;
  }
};

// the child of ExitingProcessGoesInAtOnce: its lock, locked as the process ends
static RecursiveBenaphore* exitLock = nullptr;

static void NTAPI onDetach(PVOID, DWORD reason, PVOID)
{
  if (reason != DLL_PROCESS_DETACH || exitLock == nullptr) {
    return;
  }
  // as a DLL's detach routine that reads a file through the hooks, twice
  const ULONGLONG start = ::GetTickCount64();
  for (int i = 0; i < 2; ++i) {
    exitLock->wait(HookTimeout);
    exitLock->signal();
  }
  ::TerminateProcess(::GetCurrentProcess(),
                     static_cast<UINT>(::GetTickCount64() - start));
}

#ifdef _WIN64
#pragma comment(linker, "/INCLUDE:_tls_used")
#pragma comment(linker, "/INCLUDE:benaphoreTestTls")
#pragma const_seg(".CRT$XLB")
extern "C" const PIMAGE_TLS_CALLBACK benaphoreTestTls = onDetach;
#pragma const_seg()
#else
#pragma comment(linker, "/INCLUDE:__tls_used")
#pragma comment(linker, "/INCLUDE:_benaphoreTestTls")
#pragma data_seg(".CRT$XLB")
extern "C" PIMAGE_TLS_CALLBACK benaphoreTestTls = onDetach;
#pragma data_seg()
#endif

static int exitChild()
{
  static RecursiveBenaphore lock;
  BenaphoreTestAccess::killedBeforeItsId(lock);
  exitLock = &lock;
  ::ExitProcess(0xFFFF);  // the detach routine above ends it with the time waited
}

// The thread that ends a process (a game closing) runs the DLLs' detach routines
// after ExitProcess has killed every other thread, some of them maybe inside the
// lock. It waited 30 s for each lock left with no owner id, and the game took that
// long to close; now it goes in at once.
TEST(BenaphoreTest, ExitingProcessGoesInAtOnce)
{
  wchar_t exe[MAX_PATH] = {};
  ASSERT_NE(0u, ::GetModuleFileNameW(nullptr, exe, MAX_PATH));
  std::wstring command = L"\"" + std::wstring(exe) + L"\" --exit-child";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  ASSERT_TRUE(::CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
  ::CloseHandle(pi.hThread);
  const DWORD waited = ::WaitForSingleObject(pi.hProcess, 70000);
  DWORD code         = 0;
  ::GetExitCodeProcess(pi.hProcess, &code);
  if (waited != WAIT_OBJECT_0) {
    ::TerminateProcess(pi.hProcess, 1);
  }
  ::CloseHandle(pi.hProcess);

  ASSERT_EQ(WAIT_OBJECT_0, waited);
  EXPECT_NE(0xFFFFu, code) << "the detach routine didn't run";
  EXPECT_LT(code, 1000u) << "milliseconds the exiting thread waited";
}

int main(int argc, char* argv[])
{
  // the lock writes its warnings to the "usvfs" logger
  spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");

  if (argc > 1 && std::string(argv[1]) == "--exit-child") {
    return exitChild();
  }

  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

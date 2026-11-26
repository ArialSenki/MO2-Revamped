#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <spdlog/sinks/null_sink.h>

#include "semaphore.h"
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

int main(int argc, char* argv[])
{
  // the lock writes its warnings to the "usvfs" logger
  spdlog::create<spdlog::sinks::null_sink_mt>("usvfs");

  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

#include <gtest/gtest.h>
#include <hooklib.h>
#include <cstring>
#include <iostream>
#include <thread>
#include <ttrampolinepool.h>
#include <utility.h>
#include <windows_sane.h>
// #include <boost/thread.hpp>
#include <boost/filesystem.hpp>
#include <exceptionex.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>
#include <winapi.h>

namespace fs = boost::filesystem;

#include <stringutils.h>

using namespace std;
using namespace HookLib;

class TempFile
{
public:
  TempFile(const wchar_t* relative) : wpath(winapi::wide::getModuleFileName(nullptr))
  {
    size_t path_end = wpath.rfind(L'\\');
    if (path_end != std::wstring::npos) {
      wpath.erase(path_end + 1);
      wpath += L"..\\temp\\";
      wpath += relative;
    } else
      wpath = relative;
    path =
        usvfs::shared::string_cast<std::string>(wpath, usvfs::shared::CodePage::UTF8);
  }

  const char* c_str() const { return path.c_str(); }
  const wchar_t* w_str() const { return wpath.c_str(); }

private:
  std::string path;
  std::wstring wpath;
};

static const HANDLE MARKERHANDLE = reinterpret_cast<HANDLE>(0x1CC0FFEE);
static const TempFile VALID_FILENAME{L"VALID_FILENAME"};
static const TempFile INVALID_FILENAME{L"\\<>/"};

#include "test_hooks.cpp"

#ifndef _WIN64
// A page of nops above 1 GB. The pool allocates its buffers in the same gigabyte as
// the hooked function and never below 0x40200000, so on x86 the test program's own
// data (which is below that) can't stand in for a function.
static uint8_t* allocateOriginal()
{
  for (uintptr_t at = 0x60000000; at < 0x70000000; at += 0x10000) {
    void* page = VirtualAlloc(reinterpret_cast<LPVOID>(at), 0x1000,
                              MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (page != nullptr) {
      std::memset(page, 0x90, 0x1000);  // nop, copied as it is
      return static_cast<uint8_t*>(page);
    }
  }
  return nullptr;
}
#endif

static bool stubCalled = false;

void __cdecl CreateFileStub(LPVOID)
{
  stubCalled = true;
}

class HookingTest : public testing::Test
{
public:
  void SetUp()
  {
    /*    typedef sinks::synchronous_sink<sinks::text_ostream_backend> text_sink;
        boost::shared_ptr<text_sink> sink = boost::make_shared<text_sink>();

        // Add a stream to write log to
        sink->locked_backend()->add_stream(boost::make_shared<std::ofstream>("c:\\temp\\testing_out.log"));

        // Register the sink in the logging core
        logging::core::get()->add_sink(sink);

        sink->set_filter(expr::attr<LogLevel>("Severity") >= LogLevel::Debug);*/
  }

  void TearDown() {}

private:
};

#ifdef _WIN64
// A stub that is the largest code so far learns only after it is assembled that it
// does not fit. Must be the first to use the pool. Stubs differ in size by the
// addresses written into them (short ones take shorter instructions), which fills a
// page up to where a middle one still seems to fit and a long one does not.
TEST(TrampolinePoolTest, AStubTooLargeForTheRestOfThePage)
{
  auto& pool        = TrampolinePool::instance();
  LPVOID original   = reinterpret_cast<LPVOID>(0x50000000);
  LPVOID shortValue = reinterpret_cast<LPVOID>(0x1000);
  LPVOID longValue  = reinterpret_cast<LPVOID>(0x123456789000);
  auto offset = [](LPVOID p) {
    return static_cast<size_t>(reinterpret_cast<uintptr_t>(p) & 0xfff);
  };
  // what a stub takes of the page: its address and its code
  LPVOID a = pool.storeStub(shortValue, original, shortValue);
  LPVOID b = pool.storeStub(shortValue, original, shortValue);
  const size_t shortSize = offset(b) - offset(a);
  LPVOID c = pool.storeStub(longValue, original, shortValue);
  LPVOID d = pool.storeStub(longValue, original, shortValue);
  const size_t middleSize = offset(d) - offset(c);
  ASSERT_GT(middleSize, shortSize);
  // the long one is longer again by what its second long address adds
  const size_t longSize = middleSize + (middleSize - shortSize);

  const size_t used = offset(d) - sizeof(LPVOID) + middleSize;
  const size_t fill = 4096 - middleSize - used;
  size_t shorts = 0, middles = 0;
  bool found = false;
  for (size_t m = 0; m * middleSize <= fill && !found; ++m) {
    const size_t s = (fill - m * middleSize) / shortSize;
    if (fill - m * middleSize - s * shortSize < longSize - middleSize) {
      shorts = s;
      middles = m;
      found   = true;
    }
  }
  ASSERT_TRUE(found);
  for (size_t i = 0; i < shorts; ++i) {
    pool.storeStub(shortValue, original, shortValue);
  }
  LPVOID last = d;
  for (size_t i = 0; i < middles; ++i) {
    last = pool.storeStub(longValue, original, shortValue);
  }
  LPVOID large = pool.storeStub(longValue, original, longValue);
  EXPECT_NE(reinterpret_cast<uintptr_t>(last) >> 12,
            reinterpret_cast<uintptr_t>(large) >> 12);
}
#else
// The same on x86. Every address takes four bytes there, so stubs can't be made to
// differ in size the way the x64 test does it: the large one moves some of the
// original along instead. Must be the first to use the pool.
TEST(TrampolinePoolTest, AStubTooLargeForTheRestOfThePage)
{
  auto& pool = TrampolinePool::instance();
  // readable (it is copied), and where the pool can allocate on x86: above 1 GB
  uint8_t* original = allocateOriginal();
  ASSERT_NE(nullptr, original);
  // fits a byte, which makes for a shorter instruction
  LPVOID value = reinterpret_cast<LPVOID>(0x10);
  auto offset  = [](LPVOID p) {
    return static_cast<size_t>(reinterpret_cast<uintptr_t>(p) & 0xfff);
  };
  LPVOID first        = pool.storeStub(value, original, value);
  LPVOID last         = pool.storeStub(value, original, value);
  const size_t stored = offset(last) - offset(first);  // code and pointer
  // stubs until the page has room for one more but not for two
  size_t room = 4096 - (offset(last) - sizeof(LPVOID) + stored);
  while (room >= 2 * stored) {
    last = pool.storeStub(value, original, value);
    room -= stored;
  }
  // so far every stub is a small one, which would still fit
  ASSERT_GE(room, stored);
  // this one doesn't, which shows only once it is assembled: it moves enough of the
  // original along to be just larger than the room
  size_t rerouteOffset = 0;
  LPVOID large = pool.storeStub(value, original, room - stored, &rerouteOffset);
  EXPECT_NE(reinterpret_cast<uintptr_t>(last) >> 12,
            reinterpret_cast<uintptr_t>(large) >> 12);
}
#endif

// The pool takes a new page when the code to store no longer fits the current one,
// seen before building it or only once its size is known. Only generates code,
// nothing of it runs.
TEST(TrampolinePoolTest, TakesANewPageWhenOneIsFull)
{
#ifdef _WIN64
  static uint8_t original[4096];
  std::memset(original, 0x90, sizeof(original));  // nop, copied as it is
  // how much of the original the large ones below move
  constexpr size_t movedByTrampoline = 3700, movedByStub = 3900;
  // the room left for the first trampoline, in small stubs: less than this many
  constexpr size_t roomLimit = 2;
#else
  uint8_t* original = allocateOriginal();
  ASSERT_NE(nullptr, original);
  // the code around the moved part is shorter on x86, so more has to move, and a
  // trampoline is about three times a small stub
  constexpr size_t movedByTrampoline = 4000, movedByStub = 4060;
  constexpr size_t roomLimit = 3;
#endif
  LPVOID reroute = original + 8;
  LPVOID back    = original + 16;
  auto& pool     = TrampolinePool::instance();
  auto page      = [](LPVOID p) {
    return reinterpret_cast<uintptr_t>(p) & ~uintptr_t{0xfff};
  };
  auto offset = [](LPVOID p) {
    return static_cast<size_t>(reinterpret_cast<uintptr_t>(p) & 0xfff);
  };

#ifndef _WIN64
  // x86 has one gigabyte the pool can use, so the test above left stubs in the same
  // page: start on a new one
  const LPVOID previous = pool.storeStub(reroute, original, back);
  while (page(pool.storeStub(reroute, original, back)) == page(previous)) {
  }
#endif

  // stubs until the page has room for one more but not for a trampoline
  LPVOID first        = pool.storeStub(reroute, original, back);
  LPVOID second       = pool.storeStub(reroute, original, back);
  const size_t stored = offset(second) - offset(first);  // code and pointer
  LPVOID last         = second;
  while (4096 - (offset(last) + stored - sizeof(LPVOID)) >= roomLimit * stored) {
    last = pool.storeStub(reroute, original, back);
    ASSERT_EQ(page(first), page(last));
  }
  // a trampoline is larger than that room, which shows only once it is assembled
  LPVOID trampoline = pool.storeTrampoline(reroute, original, back);
  EXPECT_NE(page(first), page(trampoline));

  // the same for a trampoline and then a stub that move much of the original
  size_t rerouteOffset = 0;
  LPVOID large =
      pool.storeTrampoline(reroute, original, movedByTrampoline, &rerouteOffset);
  EXPECT_NE(page(trampoline), page(large));
  LPVOID little = pool.storeStub(reroute, original, back);
  EXPECT_NE(page(large), page(little));
  LPVOID larger = pool.storeStub(reroute, original, movedByStub, &rerouteOffset);
  EXPECT_NE(page(little), page(larger));
  LPVOID after = pool.storeTrampoline(reroute, original, back);
  EXPECT_NE(page(larger), page(after));
}

// a thread that never entered a barrier can't leave it
TEST(TrampolinePoolTest, ReleasingABarrierNeverEntered)
{
  // the error goes to the hooks' logger, which this program doesn't set up
  const bool added = spdlog::get("hooks") == nullptr;
  if (added) {
    spdlog::stdout_logger_mt("hooks")->set_level(spdlog::level::off);
  }
  std::thread([] {
    EXPECT_EQ(nullptr, TrampolinePool::release(reinterpret_cast<LPVOID>(0x1000)));
  }).join();
  if (added) {
    spdlog::drop("hooks");
  }
}

// the crash handler opens every barrier of the thread before it writes a dump: what
// the thread was inside can be entered again
TEST(TrampolinePoolTest, EveryBarrierOfTheThreadCanBeForcedOpen)
{
  auto& pool        = TrampolinePool::instance();
  const auto first  = reinterpret_cast<LPVOID>(0x2000);
  const auto second = reinterpret_cast<LPVOID>(0x3000);
  std::thread([&] {
    // a thread that has entered none: nothing to open
    pool.forceUnlockBarrier();
  }).join();
  ASSERT_NE(nullptr, pool.barrierInt(first));
  ASSERT_NE(nullptr, pool.barrierInt(second));
  EXPECT_EQ(nullptr, pool.barrierInt(first));
  pool.forceUnlockBarrier();
  EXPECT_NE(nullptr, pool.barrierInt(first));
  EXPECT_NE(nullptr, pool.barrierInt(second));
  pool.forceUnlockBarrier();
}

// returns an NTSTATUS, which windows.h doesn't declare
using NtCloseFunction = LONG(WINAPI*)(HANDLE);

// the export, which the hook patches: called from the hook, it reaches the original
// function through the barrier
static NtCloseFunction exportedNtClose = nullptr;

LONG WINAPI THNtClose(HANDLE handle)
{
  return exportedNtClose(handle);
}

// threads that entered a barrier and exit leave no handle behind (usvfs issue 100):
// with NtClose hooked, as usvfs hooks it, the barrier's state of the thread, kept in
// Boost's thread data, was made again by the CloseHandle that freed that data at the
// thread's exit, with an event nothing closed
TEST(TrampolinePoolTest, ExitedThreadsLeaveNoHandles)
{
  static const int NUM_THREADS = 200;
  HMODULE ntdllMod = GetModuleHandleA("ntdll.dll");
  exportedNtClose =
      reinterpret_cast<NtCloseFunction>(GetProcAddress(ntdllMod, "NtClose"));
  HOOKHANDLE closeHook = InstallHook(ntdllMod, "NtClose", THNtClose);
  ASSERT_NE(INVALID_HOOK, closeHook);
  HMODULE k32Mod      = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE fileHook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (fileHook == INVALID_HOOK) {
    k32Mod   = GetModuleHandleA("kernelbase.dll");
    fileHook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }
  DWORD before = 0;
  GetProcessHandleCount(GetCurrentProcess(), &before);
  for (int i = 0; i < NUM_THREADS; ++i) {
    std::thread([] {
      CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr, OPEN_ALWAYS,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
    }).join();
  }
  DWORD after = 0;
  GetProcessHandleCount(GetCurrentProcess(), &after);
  RemoveHook(fileHook);
  RemoveHook(closeHook);
  EXPECT_LT(after, before + NUM_THREADS / 2) << before << " -> " << after;
}

// once a thread released its barrier state (usvfs does on DLL_THREAD_DETACH), its
// hooks run the original function rather than make the state again
TEST(TrampolinePoolTest, ReleasedThreadCallsOriginalFunction)
{
  const bool added = spdlog::get("hooks") == nullptr;
  if (added) {
    spdlog::stdout_logger_mt("hooks")->set_level(spdlog::level::off);
  }
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }
  HANDLE beforeRelease = INVALID_HANDLE_VALUE;
  HANDLE afterRelease  = MARKERHANDLE;
  LPVOID released      = reinterpret_cast<LPVOID>(1);
  std::thread([&] {
    beforeRelease = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    TrampolinePool::releaseThreadState();
    afterRelease = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    released = TrampolinePool::release(reinterpret_cast<LPVOID>(0x1000));
    // a second release (another DLL's detach) changes nothing
    TrampolinePool::releaseThreadState();
  }).join();
  RemoveHook(hook);
  if (added) {
    spdlog::drop("hooks");
  }
  EXPECT_EQ(MARKERHANDLE, beforeRelease);
  EXPECT_EQ(INVALID_HANDLE_VALUE, afterRelease);
  EXPECT_EQ(nullptr, released);
}

TEST(GetProcAddressTest, ReturnsValidResults)
{
  HMODULE mh = GetModuleHandleA("KernelBase.dll");
  EXPECT_NE(nullptr, mh);
  EXPECT_EQ(GetProcAddress(mh, "CreateFileA"), MyGetProcAddress(mh, "CreateFileA"));
}

TEST_F(HookingTest, CanHook)
{
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileW", THCreateFileW_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileW", THCreateFileW_1);
  }
  EXPECT_NE(INVALID_HOOK, hook);
  RemoveHook(hook);
}

TEST_F(HookingTest, CanStub)
{
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallStub(k32Mod, "CreateFileW", CreateFileStub);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallStub(k32Mod, "CreateFileW", CreateFileStub);
  }
  EXPECT_NE(INVALID_HOOK, hook);
  RemoveHook(hook);
}

TEST_F(HookingTest, RemoveHook)
{
  // test that we can remove a hook
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }

  EXPECT_NE(INVALID_HOOK, hook);
  RemoveHook(hook);
  HANDLE test = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  EXPECT_EQ(INVALID_HANDLE_VALUE, test);
}

TEST_F(HookingTest, CreateFileStubTest)
{
  stubCalled = false;
  // test if our stub works
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallStub(k32Mod, "CreateFileA", CreateFileStub);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallStub(k32Mod, "CreateFileA", CreateFileStub);
  }
  EXPECT_NE(INVALID_HOOK, hook);
  HANDLE test = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  RemoveHook(hook);
  EXPECT_EQ(true, stubCalled);
  EXPECT_EQ(INVALID_HANDLE_VALUE, test);
}

TEST_F(HookingTest, CreateFileHook)
{
  // test if our hook works
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }
  HANDLE test = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  RemoveHook(hook);
  EXPECT_EQ(MARKERHANDLE, test);
}

TEST_F(HookingTest, CreateFileWHook)
{
  // test if our hook works
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileW", THCreateFileW_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileW", THCreateFileW_1);
  }
  HANDLE test = CreateFileW(INVALID_FILENAME.w_str(), 0x42, 0x43,
                            (LPSECURITY_ATTRIBUTES)0x44, 0x45, 0x46, (HANDLE)0x47);
  RemoveHook(hook);
  EXPECT_EQ(MARKERHANDLE, test);
}

TEST_F(HookingTest, CreateFileHookRecursion)
{
  // test that the trampoline works, so we can call the original function from
  // within the hook
  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }
  HANDLE test = CreateFileA(VALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  RemoveHook(hook);
  EXPECT_NE(MARKERHANDLE, test);
}

TEST_F(HookingTest, Threading)
{
  // test that multiple threads can concurrently call a hooked function without
  // incorrect results.
  // TODO: this test doesn't reliably find thread-unsafeties
  // NOTE: the hooklib currently does not claim that hook installation or removal
  //   is thread-safe, only the hooked functions shouldn't become less thread-safe by
  //   being hooked!

  static const int NUM_THREADS = 100;
  static const int NUM_TRIES   = 1000;

  HMODULE k32Mod  = GetModuleHandleA("kernel32.dll");
  HOOKHANDLE hook = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  if (hook == INVALID_HOOK) {
    k32Mod = GetModuleHandleA("kernelbase.dll");
    hook   = InstallHook(k32Mod, "CreateFileA", THCreateFileA_1);
  }
  std::thread threads[NUM_THREADS];
  for (int i = 0; i < NUM_THREADS; ++i) {
    threads[i] = std::thread([i] {
      for (int count = 0; count < NUM_TRIES; ++count) {
        HANDLE test = CreateFileA(INVALID_FILENAME.c_str(), GENERIC_READ, 0, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        EXPECT_EQ(MARKERHANDLE, test);
      }
    });
  }

  for (int i = 0; i < NUM_THREADS; ++i) {
    threads[i].join();
  }

  RemoveHook(hook);
}

// ---- hooks on code made for the purpose: every start of a function that hooklib
// knows (a short jump to a long jump, the same through a rip-relative variable, a long
// jump, plain code with and without room before it) and the ones it refuses

namespace
{
typedef int (*SynthFn)();

int synthReplacement()
{
  return 42;
}

bool synthStubCalled = false;
void __cdecl synthStub(LPVOID)
{
  synthStubCalled = true;
}

// a page of int3 with the function under test at 0x100, the code it ends up in
// (mov eax, 1; ret) at 0x800 and a pointer variable at 0x400
struct SynthCode
{
  // a copy-on-write view of a section, like the code of a DLL: hooklib asks for
  // PAGE_EXECUTE_WRITECOPY, which private memory doesn't allow
  HANDLE section = nullptr;
  LPBYTE page    = nullptr;

  SynthCode()
  {
    section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE,
                                 0, 0x1000, nullptr);
    if (section) {
      // close to the system DLLs, where the trampolines of the other tests are: a
      // jump written into the code reaches 2 GB at most
      const auto nearBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(L"kernelbase.dll"));
      for (uintptr_t offset = 0x2000000; !page && offset < 0x40000000; offset += 0x10000) {
        page = static_cast<LPBYTE>(
            MapViewOfFileEx(section, FILE_MAP_COPY | FILE_MAP_EXECUTE, 0, 0, 0x1000,
                            reinterpret_cast<LPVOID>(nearBase + offset)));
      }
    }
    if (!page) {
      throw std::runtime_error("no memory for the test code");
    }
    memset(page, 0xCC, 0x1000);
    const BYTE target[] = {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3};
    memcpy(impl(), target, sizeof(target));
  }

  ~SynthCode()
  {
    UnmapViewOfFile(page);
    CloseHandle(section);
  }

  // read and execute only from here on: what hooklib puts the code back to
  void seal() const
  {
    DWORD old = 0;
    VirtualProtect(page, 0x1000, PAGE_EXECUTE_READ, &old);
  }

  SynthCode(const SynthCode&)            = delete;
  SynthCode& operator=(const SynthCode&) = delete;

  LPBYTE fn() const { return page + 0x100; }
  LPBYTE impl() const { return page + 0x800; }
  LPBYTE variable() const { return page + 0x400; }
  int call() const { return reinterpret_cast<SynthFn>(fn())(); }

  void put(size_t offset, std::initializer_list<BYTE> bytes) const
  {
    memcpy(fn() + offset, bytes.begin(), bytes.size());
  }

  // E9 rel32 to `to` at fn() + offset
  void longJump(size_t offset, LPBYTE to) const
  {
    LPBYTE at         = fn() + offset;
    const int32_t rel = static_cast<int32_t>(to - (at + 5));
    *at               = 0xE9;
    memcpy(at + 1, &rel, sizeof(rel));
  }
};

// EB 0E: a short jump to the long jump at fn() + 16
void shortJumpToLong(const SynthCode& c)
{
  c.put(0, {0xEB, 0x0E});
}

// a function that takes stack space, returns 0 and has nothing that can't be moved
#ifdef _WIN64
// sub rsp, 40; xor eax, eax; add rsp, 40; ret
const BYTE PLAIN_BODY[] = {0x48, 0x83, 0xEC, 0x28, 0x31, 0xC0,
                           0x48, 0x83, 0xC4, 0x28, 0xC3};
#else
// sub esp, 40; xor eax, eax; add esp, 40; ret (as x86 code the x64 bytes start with
// "dec eax" and return -1)
const BYTE PLAIN_BODY[] = {0x83, 0xEC, 0x28, 0x31, 0xC0, 0x83, 0xC4, 0x28, 0xC3};
#endif
}  // namespace


TEST(SyntheticHookTest, ChainedPatch)
{
  for (bool stub : {false, true}) {
    SynthCode c;
    shortJumpToLong(c);
    c.longJump(16, c.impl());
    c.seal();
    ASSERT_EQ(1, c.call());

    synthStubCalled = false;
    HookError err   = ERR_NONE;
    HOOKHANDLE h    = stub ? InstallStub(c.fn(), synthStub, &err)
                           : InstallHook(c.fn(), synthReplacement, &err);
    ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
    EXPECT_STREQ("chained patch", GetHookType(h));
    EXPECT_NE(nullptr, GetDetour(h));
    EXPECT_EQ(stub ? 1 : 42, c.call());
    EXPECT_EQ(stub, synthStubCalled);
    RemoveHook(h);
    EXPECT_EQ(1, c.call());
  }
}

TEST(SyntheticHookTest, RipIndirection)
{
  for (bool stub : {false, true}) {
    SynthCode c;
    shortJumpToLong(c);
    // FF 25 rel32: jmp [rip + rel32], the variable holds the address to go to
    c.put(16, {0xFF, 0x25, 0, 0, 0, 0});
#ifdef _WIN64
    const int32_t rel = static_cast<int32_t>(c.variable() - (c.fn() + 16 + 6));
#else
    // x86 has no rip-relative addressing: the same bytes take the variable's address
    const auto rel = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(c.variable()));
#endif
    memcpy(c.fn() + 18, &rel, sizeof(rel));
    const uintptr_t target = reinterpret_cast<uintptr_t>(c.impl());
    memcpy(c.variable(), &target, sizeof(target));
    c.seal();
    ASSERT_EQ(1, c.call());

    synthStubCalled = false;
    HookError err   = ERR_NONE;
#ifdef _WIN64
    HOOKHANDLE h = stub ? InstallStub(c.fn(), synthStub, &err)
                        : InstallHook(c.fn(), synthReplacement, &err);
    ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
    EXPECT_STREQ("rip indirection modified", GetHookType(h));
    EXPECT_EQ(stub ? 1 : 42, c.call());
    EXPECT_EQ(stub, synthStubCalled);
    RemoveHook(h);
    EXPECT_EQ(1, c.call());
#else
    // Redirecting the variable of such a jump is x64 only: hooklib knows it by its
    // rip-relative operand, and on x86 reads 5 bytes of this 6 byte jump. There the
    // function is refused, and has to be left as it was.
    BYTE before[32];
    memcpy(before, c.fn(), sizeof(before));
    HOOKHANDLE h = stub ? InstallStub(c.fn(), synthStub, &err)
                        : InstallHook(c.fn(), synthReplacement, &err);
    EXPECT_EQ(INVALID_HOOK, h);
    EXPECT_EQ(ERR_JUMP, err);
    EXPECT_EQ(0, memcmp(before, c.fn(), sizeof(before)));
    EXPECT_EQ(0, memcmp(c.variable(), &target, sizeof(target)));
    EXPECT_EQ(1, c.call());
    EXPECT_FALSE(synthStubCalled);
#endif
  }
}

TEST(SyntheticHookTest, ForeignHook)
{
  for (bool stub : {false, true}) {
    SynthCode c;
    c.longJump(0, c.impl());  // a hook somebody else made
    c.seal();
    ASSERT_EQ(1, c.call());

    synthStubCalled = false;
    HookError err   = ERR_NONE;
    HOOKHANDLE h    = stub ? InstallStub(c.fn(), synthStub, &err)
                           : InstallHook(c.fn(), synthReplacement, &err);
    ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
    EXPECT_STREQ("chained patch", GetHookType(h));
    EXPECT_EQ(stub ? 1 : 42, c.call());
    EXPECT_EQ(stub, synthStubCalled);
    RemoveHook(h);
    EXPECT_EQ(1, c.call());
  }
}

TEST(SyntheticHookTest, PlainCode)
{
  for (bool room : {false, true}) {
    for (bool stub : {false, true}) {
      SynthCode c;
      memcpy(c.fn(), PLAIN_BODY, sizeof(PLAIN_BODY));
      if (room) {
        // room for a jump in front of the function: it is hooked in two parts
        memset(c.fn() - 8, 0x90, 8);
      }
      c.seal();
      ASSERT_EQ(0, c.call());

      synthStubCalled = false;
      HookError err   = ERR_NONE;
      HOOKHANDLE h    = stub ? InstallStub(c.fn(), synthStub, &err)
                             : InstallHook(c.fn(), synthReplacement, &err);
      ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
      EXPECT_STREQ(room ? "64-bit hot patch" : "overwrite", GetHookType(h));
      EXPECT_EQ(stub ? 0 : 42, c.call());
      EXPECT_EQ(stub, synthStubCalled);
      RemoveHook(h);
      EXPECT_EQ(0, c.call());
    }
  }
}

TEST(SyntheticHookTest, RelativeJumpInTheMovedCode)
{
  // nop; nop; jmp +1; nop; (the jump goes over a nop) mov eax, 1; ret
  SynthCode c;
  c.put(0, {0x90, 0x90, 0xEB, 0x01, 0x90, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
  c.seal();
  ASSERT_EQ(1, c.call());

  synthStubCalled = false;
  HookError err   = ERR_NONE;
  HOOKHANDLE h    = InstallStub(c.fn(), synthStub, &err);
  ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
  EXPECT_EQ(1, c.call());  // the jump in the code that was moved still lands
  EXPECT_TRUE(synthStubCalled);
  RemoveHook(h);
  EXPECT_EQ(1, c.call());
}

TEST(SyntheticHookTest, ManyHooksFillTheBuffers)
{
  // PLAIN_BODY, 120 times; a hook takes about a
  // hundred bytes of the page that holds the code for it, so the pool needs more pages
  SynthCode c;
  const size_t count = 120;
  for (size_t i = 0; i < count; ++i) {
    memcpy(c.page + (i + 1) * 16, PLAIN_BODY, sizeof(PLAIN_BODY));
  }
  c.seal();

  std::vector<HOOKHANDLE> handles;
  for (size_t i = 0; i < count; ++i) {
    HookError err = ERR_NONE;
    LPVOID at     = c.page + (i + 1) * 16;
    HOOKHANDLE h  = (i % 2) ? InstallStub(at, synthStub, &err)
                            : InstallHook(at, synthReplacement, &err);
    ASSERT_NE(INVALID_HOOK, h) << i << ": " << GetErrorString(err);
    handles.push_back(h);
  }
  for (size_t i = 0; i < count; ++i) {
    EXPECT_EQ((i % 2) ? 0 : 42, reinterpret_cast<SynthFn>(c.page + (i + 1) * 16)()) << i;
  }
  for (auto it = handles.rbegin(); it != handles.rend(); ++it) {
    RemoveHook(*it);
  }
  for (size_t i = 0; i < count; ++i) {
    EXPECT_EQ(0, reinterpret_cast<SynthFn>(c.page + (i + 1) * 16)()) << i;
  }
}

TEST(GetProcAddressTest, RefusesWhatIsNotAnImage)
{
  alignas(16) BYTE image[512] = {};
  auto* dos                   = reinterpret_cast<PIMAGE_DOS_HEADER>(image);

  // no DOS header, no NT header, no export directory in the optional header
  EXPECT_EQ(nullptr, MyGetProcAddress(reinterpret_cast<HMODULE>(image), "x"));
  dos->e_magic  = IMAGE_DOS_SIGNATURE;
  dos->e_lfanew = 64;
  EXPECT_EQ(nullptr, MyGetProcAddress(reinterpret_cast<HMODULE>(image), "x"));
  auto* nt      = reinterpret_cast<PIMAGE_NT_HEADERS>(image + 64);
  nt->Signature = IMAGE_NT_SIGNATURE;
  nt->OptionalHeader.NumberOfRvaAndSizes = 0;
  EXPECT_EQ(nullptr, MyGetProcAddress(reinterpret_cast<HMODULE>(image), "x"));

  // a name that the module doesn't export
  HMODULE kernelbase = GetModuleHandleA("kernelbase.dll");
  EXPECT_EQ(nullptr, MyGetProcAddress(kernelbase, "NoSuchFunctionUsvfs"));
}

TEST(SyntheticHookTest, Refused)
{
  HookError err = ERR_NONE;

  // starts on a jump that does not lead to another jump
  {
    SynthCode c;
    c.put(0, {0xEB, 0x02, 0x90, 0x90, 0x90, 0x90});
    EXPECT_EQ(INVALID_HOOK, InstallHook(c.fn(), synthReplacement, &err));
    EXPECT_EQ(ERR_JUMP, err);
    EXPECT_STREQ("Function starts on a jump", GetErrorString(err));
  }
  // ends before there is room for a jump
  {
    SynthCode c;
    c.put(0, {0x31, 0xC0, 0xC3});
    EXPECT_EQ(INVALID_HOOK, InstallHook(c.fn(), synthReplacement, &err));
    EXPECT_EQ(ERR_FUNCEND, err);
    EXPECT_STREQ("Function too short", GetErrorString(err));
  }
#ifdef _WIN64
  // an instruction that can't be moved
  {
    SynthCode c;
    c.put(0, {0x48, 0x8B, 0x05, 0x10, 0x00, 0x00, 0x00, 0xC3});
    EXPECT_EQ(INVALID_HOOK, InstallHook(c.fn(), synthReplacement, &err));
    EXPECT_EQ(ERR_RIP, err);
    EXPECT_STREQ("RIP-relative addressing can't be relocated.", GetErrorString(err));
  }
  // an indirect call through rsp can't be moved either
  {
    SynthCode c;
    c.put(0, {0xFF, 0x14, 0x24, 0x90, 0x90, 0x90});
    EXPECT_EQ(INVALID_HOOK, InstallHook(c.fn(), synthReplacement, &err));
    EXPECT_EQ(ERR_RIP, err);
  }
#else
  // The two x64 cases (an operand relative to rip, a call through rsp) are not
  // refusals in x86 code: there is no rip-relative addressing, the same bytes mean an
  // absolute address, and hooklib only looks for the 64-bit registers. Such an
  // instruction is moved and has to keep working.
  {
    SynthCode c;
    const int value = 7;
    // mov eax, [variable]; ret
    c.put(0, {0xA1, 0, 0, 0, 0, 0xC3});
    const auto at = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(c.variable()));
    memcpy(c.fn() + 1, &at, sizeof(at));
    memcpy(c.variable(), &value, sizeof(value));
    c.seal();
    ASSERT_EQ(7, c.call());
    synthStubCalled = false;
    HOOKHANDLE h    = InstallStub(c.fn(), synthStub, &err);
    ASSERT_NE(INVALID_HOOK, h) << GetErrorString(err);
    EXPECT_EQ(7, c.call());
    EXPECT_TRUE(synthStubCalled);
    RemoveHook(h);
    EXPECT_EQ(7, c.call());
  }
#endif
  // a short jump that is neither a hot patch nor leads to a long jump
  {
    SynthCode c;
    c.put(0, {0xEB, 0x0E});
    c.put(16, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90});
    EXPECT_EQ(INVALID_HOOK, InstallHook(c.fn(), synthReplacement, &err));
  }
  // nothing to hook
  EXPECT_EQ(INVALID_HOOK, InstallHook(nullptr, synthReplacement, &err));
  EXPECT_EQ(ERR_INVALIDPARAMETERS, err);
  EXPECT_STREQ("Invalid parameters", GetErrorString(err));
  EXPECT_EQ(INVALID_HOOK, InstallStub(nullptr, synthStub, &err));
  EXPECT_EQ(ERR_INVALIDPARAMETERS, err);
  EXPECT_EQ(INVALID_HOOK, InstallHook(static_cast<LPVOID>(nullptr), synthReplacement));
  EXPECT_STREQ("No Error", GetErrorString(ERR_NONE));
  EXPECT_STREQ("Relative Jump can't be relocated.", GetErrorString(ERR_RELJUMP));
  EXPECT_STREQ("Unkown error code", GetErrorString(static_cast<HookError>(99)));

  // handles that don't exist
  EXPECT_STREQ("invalid handle", GetHookType(0x7fffff00));
  EXPECT_EQ(nullptr, GetDetour(0x7fffff00));
  RemoveHook(0x7fffff00);
}

int main(int argc, char** argv)
{
  auto logger = spdlog::stdout_logger_mt("usvfs");
  logger->set_level(spdlog::level::warn);
  TrampolinePool::initialize();
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

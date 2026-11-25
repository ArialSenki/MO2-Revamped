#include "semaphore.h"
#include "exceptionex.h"

// A thread that waits this long for an owner that is still running writes a
// warning, and after the second limit it gives up and goes in anyway, as the
// lock always did: a hang of the whole program is worse. Ordinary contention
// never comes close; it would take a real deadlock.
static constexpr ULONGLONG LiveOwnerWarnMs   = 5000;
static constexpr ULONGLONG LiveOwnerGiveUpMs = 30000;

// whether the thread is known to have ended; an id of 0 (the owner is just
// coming or going) or one that can't be checked counts as running
static bool threadEnded(DWORD threadId)
{
  if (threadId == 0) {
    return false;
  }

  HANDLE thread = ::OpenThread(SYNCHRONIZE, FALSE, threadId);
  if (thread == nullptr) {
    // no such thread any more
    return ::GetLastError() == ERROR_INVALID_PARAMETER;
  }

  const bool ended = ::WaitForSingleObject(thread, 0) == WAIT_OBJECT_0;
  ::CloseHandle(thread);
  return ended;
}

// The semaphore starts at 0: the first thread goes in through the counter alone,
// and each later one waits for a release. It used to start at 1, so the first
// thread to wait went straight in next to the owner and from then on there was
// always a spare unit: under contention two or more threads ran inside the hook
// context at once.
RecursiveBenaphore::RecursiveBenaphore() : m_Counter(0), m_OwnerId(0UL), m_Recursion(0)
{
  m_Semaphore = ::CreateSemaphore(nullptr, 0, 1, nullptr);
}

RecursiveBenaphore::~RecursiveBenaphore()
{
  ::CloseHandle(m_Semaphore);
}

// The timeout is how often a waiting thread checks on the owner. It used to give
// up after four timeouts (about 800 ms) even while the owner was still inside,
// and go in next to it. Now it only takes over from an owner that has ended
// without letting go, see LiveOwnerGiveUpMs for the last resort.
void RecursiveBenaphore::wait(DWORD timeout)
{
  DWORD tid = ::GetCurrentThreadId();

  if (::_InterlockedIncrement(&m_Counter) > 1) {
    if (tid != m_OwnerId) {
      const ULONGLONG start = ::GetTickCount64();
      bool warned           = false;

      while (::WaitForSingleObject(m_Semaphore, timeout) != WAIT_OBJECT_0) {
        const DWORD owner = m_OwnerId;

        if (threadEnded(owner)) {
          // the ended owner never takes back its share of the counter; without
          // this, the next release would let a waiter in next to the new owner
          ::_InterlockedExchangeAdd(&m_Counter, -static_cast<LONG>(m_Recursion));
          m_Recursion = 0;
          spdlog::get("usvfs")->error("thread {} ended without releasing the mutex",
                                      owner);
          break;
        }

        const ULONGLONG waited = ::GetTickCount64() - start;
        if (waited >= LiveOwnerGiveUpMs) {
          m_Recursion = 0;
          spdlog::get("usvfs")->error(
              "thread {} kept the mutex for {} ms, going in anyway", owner, waited);
          break;
        }

        if (!warned && waited >= LiveOwnerWarnMs) {
          warned = true;
          spdlog::get("usvfs")->warn("thread {} waits for the mutex held by thread {}",
                                     tid, owner);
        }
      }
    }
  }
  m_OwnerId = tid;
  ++m_Recursion;
}

void RecursiveBenaphore::signal()
{
  if (m_Recursion == 0) {
    return;
  }
  // no validation the signaling thread is the one owning the lock
  DWORD recursion = --m_Recursion;
  if (recursion == 0) {
    m_OwnerId = 0;
  }
  DWORD result = ::_InterlockedDecrement(&m_Counter);
  if (result > 0) {
    if (recursion == 0) {
      ::ReleaseSemaphore(m_Semaphore, 1, nullptr);
    }
  }
}

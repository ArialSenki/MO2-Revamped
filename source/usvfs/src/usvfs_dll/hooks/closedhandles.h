#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <windows.h>

namespace usvfs
{

// A counter per handle value, readable without any lock (values that share a counter
// add up): a zero counter means the value certainly isn't counted.
class HandleCounters
{
public:
  bool mayHold(HANDLE handle) const noexcept
  {
    return m_counts[index(handle)].load(std::memory_order_acquire) != 0;
  }
  void add(HANDLE handle) noexcept
  {
    m_counts[index(handle)].fetch_add(1, std::memory_order_acq_rel);
  }
  void remove(HANDLE handle) noexcept
  {
    m_counts[index(handle)].fetch_sub(1, std::memory_order_acq_rel);
  }

private:
  static constexpr size_t kCounters = 16384;

  static size_t index(HANDLE handle) noexcept
  {
    // handle values are multiples of 4
    return (reinterpret_cast<uintptr_t>(handle) >> 2) % kCounters;
  }

  std::array<std::atomic<uint32_t>, kCounters> m_counts{};
};

// Closed handles that a handle registry still has to forget.
//
// The NtClose hook must never wait for a lock, and that includes the heap's:
// hooking libraries such as MinHook suspend every other thread one by one and close
// each thread handle while the earlier ones stay suspended. A thread suspended
// inside a registry's locked part, or inside the heap, then holds that lock until
// the closing thread resumes it, which it never does if its own close waits for
// that lock (Elden Ring hung at start, 2026-12-05). So a close neither locks a
// registry nor frees its entry: it notes the handle here, without allocating, and
// the registry forgets it the next time it takes its lock to add something.
//
// A closed handle's value can only come back from an open that completes after
// the close, and every insert forgets the noted handles first, so a noted handle
// never removes a newer entry. Until then lookups treat a noted handle as unknown.
//
// Only when the slots are nearly full (about nine hundred closes of handles the
// registry has, and nothing added since) does a close forget them itself, if the
// registry's lock is free; that frees memory. A handle that finds no slot and the
// lock taken keeps its entry, which matters only if its value comes back from an
// open the registry doesn't see (DuplicateHandle, say).
template <size_t Slots>
class ClosedHandles
{
public:
  // false when every slot is taken
  bool note(HANDLE handle) noexcept
  {
    // counted before a slot is taken, so a zero counter always means no slot holds
    // the value and the count never drops below the taken slots
    m_noted.add(handle);
    m_count.fetch_add(1, std::memory_order_acq_rel);
    for (std::atomic<HANDLE>& slot : m_slots) {
      HANDLE empty = nullptr;
      if (slot.compare_exchange_strong(empty, handle, std::memory_order_acq_rel)) {
        return true;
      }
    }
    m_count.fetch_sub(1, std::memory_order_acq_rel);  // cov-exclude: every slot taken
    m_noted.remove(handle);                           // cov-exclude: as above
    return false;                                     // cov-exclude: as above
  }

  bool contains(HANDLE handle) const noexcept
  {
    if (!m_noted.mayHold(handle)) {
      return false;
    }
    for (const std::atomic<HANDLE>& slot : m_slots) {
      if (slot.load(std::memory_order_acquire) == handle) {
        return true;
      }
    }
    return false;
  }

  bool nearlyFull() const noexcept
  {
    return m_count.load(std::memory_order_acquire) >= Slots - Slots / 8;
  }

  // calls forget(handle) for each noted handle and frees its slot; the caller holds
  // the registry's lock exclusively
  template <typename Forget>
  void drain(Forget&& forget)
  {
    if (m_count.load(std::memory_order_acquire) == 0) {
      return;
    }
    for (std::atomic<HANDLE>& slot : m_slots) {
      const HANDLE handle = slot.load(std::memory_order_acquire);
      if (handle == nullptr) {
        continue;
      }
      // forgotten before the slot is freed, so contains() sees it until it is gone
      forget(handle);
      slot.store(nullptr, std::memory_order_release);
      m_noted.remove(handle);
      m_count.fetch_sub(1, std::memory_order_acq_rel);
    }
  }

private:
  std::array<std::atomic<HANDLE>, Slots> m_slots{};
  std::atomic<size_t> m_count{0};
  HandleCounters m_noted;
};

}  // namespace usvfs

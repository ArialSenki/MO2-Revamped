// MO2 Revamped: failures a test can't get from the disk (not shipped). It rewrites one
// module's import of a Windows function (shell_seam.h), so only the files a test names are
// touched and only while its object lives. One of each at a time.
#pragma once

#include "shell_seam.h"

#include <algorithm>
#include <cwctype>
#include <functional>
#include <string>
#include <thread>

namespace faultseam
{
// whether the file open as `file` has `part` in its path (any case)
inline bool pathHas(HANDLE file, const std::wstring& part)
{
  wchar_t path[2048] = {};
  const DWORD length = ::GetFinalPathNameByHandleW(file, path, 2047, 0);
  if (length == 0 || length >= 2047) {
    return false;
  }
  return std::search(path, path + length, part.begin(), part.end(),
                     [](wchar_t a, wchar_t b) {
                       return std::towlower(a) == std::towlower(b);
                     }) != path + length;
}

// WriteFile, as `module` calls it, fails with `error` (a full disk) for the files
// with `part` in their path, for the writes of at least `atLeast` bytes (a small file
// written in one go still fits, a long one doesn't)
class FailWrites
{
public:
  FailWrites(const wchar_t* module, std::wstring part, DWORD error = ERROR_DISK_FULL,
             DWORD atLeast = 0)
      : m_module(module)
  {
    state()       = {std::move(part), error, 0, &::WriteFile, atLeast};
    ULONG_PTR was = 0;
    shellseam::replaceImport("WriteFile", &write, was, m_module);
    state().real = reinterpret_cast<Write>(was);
  }

  ~FailWrites()
  {
    ULONG_PTR real = reinterpret_cast<ULONG_PTR>(state().real);
    shellseam::replaceImport<Write>("WriteFile", nullptr, real, m_module);
  }

  FailWrites(const FailWrites&)            = delete;
  FailWrites& operator=(const FailWrites&) = delete;

  // how many writes failed
  int failed() const { return state().failed; }

private:
  using Write = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);

  struct State
  {
    std::wstring part;
    DWORD error   = 0;
    int failed    = 0;
    Write real    = nullptr;
    DWORD atLeast = 0;
  };

  static State& state()
  {
    static State s;
    return s;
  }

  static BOOL WINAPI write(HANDLE file, LPCVOID data, DWORD size, LPDWORD written,
                           LPOVERLAPPED overlapped)
  {
    if (size >= state().atLeast && ::GetFileType(file) == FILE_TYPE_DISK &&
        pathHas(file, state().part)) {
      ++state().failed;
      if (written != nullptr) {
        *written = 0;
      }
      ::SetLastError(state().error);
      return FALSE;
    }
    return state().real(file, data, size, written, overlapped);
  }

  const wchar_t* m_module;
};

// ReadFile, as `module` calls it, fails with `error` (a lock another program holds) for
// the files with `part` in their path, for the reads that start at `from` or further
// (the start of the file read, the rest held); the others read as usual
class FailReads
{
public:
  FailReads(const wchar_t* module, std::wstring part, DWORD error = ERROR_LOCK_VIOLATION,
            LONGLONG from = 0)
      : m_module(module)
  {
    state()       = {std::move(part), error, 0, &::ReadFile, from};
    ULONG_PTR was = 0;
    shellseam::replaceImport("ReadFile", &read, was, m_module);
    state().real = reinterpret_cast<Read>(was);
  }

  ~FailReads()
  {
    ULONG_PTR real = reinterpret_cast<ULONG_PTR>(state().real);
    shellseam::replaceImport<Read>("ReadFile", nullptr, real, m_module);
  }

  FailReads(const FailReads&)            = delete;
  FailReads& operator=(const FailReads&) = delete;

  // how many reads failed
  int failed() const { return state().failed; }

private:
  using Read = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);

  struct State
  {
    std::wstring part;
    DWORD error   = 0;
    int failed    = 0;
    Read real     = nullptr;
    LONGLONG from = 0;
  };

  static State& state()
  {
    static State s;
    return s;
  }

  // where a read of `file` starts
  static LONGLONG at(HANDLE file, LPOVERLAPPED overlapped)
  {
    if (overlapped != nullptr) {
      return (LONGLONG(overlapped->OffsetHigh) << 32) | overlapped->Offset;
    }
    LARGE_INTEGER zero = {}, pos = {};
    return ::SetFilePointerEx(file, zero, &pos, FILE_CURRENT) ? pos.QuadPart : 0;
  }

  static BOOL WINAPI read(HANDLE file, LPVOID data, DWORD size, LPDWORD done,
                          LPOVERLAPPED overlapped)
  {
    if (::GetFileType(file) == FILE_TYPE_DISK && pathHas(file, state().part) &&
        (state().from == 0 || at(file, overlapped) >= state().from)) {
      ++state().failed;
      if (done != nullptr) {
        *done = 0;
      }
      ::SetLastError(state().error);
      return FALSE;
    }
    return state().real(file, data, size, done, overlapped);
  }

  const wchar_t* m_module;
};

// SetEndOfFile, as `module` calls it, fails with a full disk: no file gets another size
class FailResize
{
public:
  explicit FailResize(const wchar_t* module) : m_module(module)
  {
    m_real = 0;
    shellseam::replaceImport("SetEndOfFile", &fail, m_real, m_module);
  }

  ~FailResize()
  {
    shellseam::replaceImport<decltype(&::SetEndOfFile)>("SetEndOfFile", nullptr, m_real,
                                                        m_module);
  }

  FailResize(const FailResize&)            = delete;
  FailResize& operator=(const FailResize&) = delete;

private:
  static BOOL WINAPI fail(HANDLE)
  {
    ::SetLastError(ERROR_DISK_FULL);
    return FALSE;
  }

  const wchar_t* m_module;
  ULONG_PTR m_real = 0;
};

// whether `path` has `part` in it (any case)
inline bool nameHas(const wchar_t* path, const std::wstring& part)
{
  if (path == nullptr) {
    return false;
  }
  const std::wstring p(path);
  return std::search(p.begin(), p.end(), part.begin(), part.end(),
                     [](wchar_t a, wchar_t b) {
                       return std::towlower(a) == std::towlower(b);
                     }) != p.end();
}

// `function`, as `module` calls it (nullptr: the test program itself), answers `result`
// with `error` while this lives, for the calls `when` picks (all of them without one);
// the others reach the real function. One of each signature at a time
template <class R, class... Args>
class FailImport
{
public:
  using Fn   = R(WINAPI*)(Args...);
  using When = std::function<bool(Args...)>;

  FailImport(const char* function, const wchar_t* module, R result, DWORD error,
             When when = {})
      : m_function(function), m_module(module)
  {
    state()       = {result, error, std::move(when), 0, nullptr};
    ULONG_PTR was = 0;
    shellseam::replaceImport(function, &fake, was, module);
    state().real = reinterpret_cast<Fn>(was);
  }

  ~FailImport()
  {
    ULONG_PTR real = reinterpret_cast<ULONG_PTR>(state().real);
    shellseam::replaceImport<Fn>(m_function, nullptr, real, m_module);
  }

  FailImport(const FailImport&)            = delete;
  FailImport& operator=(const FailImport&) = delete;

  // how many calls were answered
  int failed() const { return state().failed; }

  // the real function, for a `when` that calls it itself
  static Fn real() { return state().real; }

private:
  struct State
  {
    R result{};
    DWORD error = 0;
    When when;
    int failed = 0;
    Fn real    = nullptr;
  };

  static State& state()
  {
    static State s;
    return s;
  }

  static R WINAPI fake(Args... args)
  {
    if (!state().when || state().when(args...)) {
      ++state().failed;
      ::SetLastError(state().error);
      return state().result;
    }
    return state().real(args...);
  }

  const char* m_function;
  const wchar_t* m_module;
};

// ends the test, failed, when its object still lives after `ms`: for code that must
// return and could loop for ever
class HangGuard
{
public:
  explicit HangGuard(const char* what, DWORD ms = 5000)
      : m_done(::CreateEventW(nullptr, TRUE, FALSE, nullptr)),
        m_thread([this, what, ms] {
          if (::WaitForSingleObject(m_done, ms) == WAIT_TIMEOUT) {
            std::printf("FAIL: still not back after %lu ms: %s\n", ms, what);
            std::fflush(stdout);
            ::TerminateProcess(::GetCurrentProcess(), 3);
          }
        })
  {}

  ~HangGuard()
  {
    ::SetEvent(m_done);
    m_thread.join();
    ::CloseHandle(m_done);
  }

  HangGuard(const HangGuard&)            = delete;
  HangGuard& operator=(const HangGuard&) = delete;

private:
  HANDLE m_done;
  std::thread m_thread;
};

// the archive library (archive.dll) can't load 7z.dll, as in a broken install
class NoArchiveLibrary
{
public:
  NoArchiveLibrary()
  {
    shellseam::replaceImport("LoadLibraryA", &none, m_real, L"archive.dll");
  }

  ~NoArchiveLibrary()
  {
    shellseam::replaceImport<decltype(&::LoadLibraryA)>("LoadLibraryA", nullptr, m_real,
                                                        L"archive.dll");
  }

  NoArchiveLibrary(const NoArchiveLibrary&)            = delete;
  NoArchiveLibrary& operator=(const NoArchiveLibrary&) = delete;

private:
  static HMODULE WINAPI none(LPCSTR)
  {
    ::SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
  }

  ULONG_PTR m_real = 0;
};

// an exclusive lock on every byte of a file, held by another handle: it opens, and
// reading or writing it fails
class LockedBytes
{
public:
  explicit LockedBytes(const std::wstring& path)
      : m_file(::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
  {
    OVERLAPPED all = {};
    m_locked       = m_file != INVALID_HANDLE_VALUE &&
               ::LockFileEx(m_file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                            0, MAXDWORD, MAXDWORD, &all) != FALSE;
  }

  ~LockedBytes()
  {
    if (m_file != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_file);
    }
  }

  LockedBytes(const LockedBytes&)            = delete;
  LockedBytes& operator=(const LockedBytes&) = delete;

  bool locked() const { return m_locked; }

private:
  HANDLE m_file;
  bool m_locked = false;
};
}  // namespace faultseam

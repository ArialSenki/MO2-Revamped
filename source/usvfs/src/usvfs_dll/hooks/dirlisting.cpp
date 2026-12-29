#include "dirlisting.h"
#include "closedhandles.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <boost/filesystem.hpp>

#include <loghelpers.h>
#include <stringcast.h>
#include <stringutils.h>
#include <unicodestring.h>

#include "../hookcallcontext.h"
#include "../hookcontext.h"
#include "../maptracker.h"

namespace ush = usvfs::shared;

#ifndef STATUS_INVALID_INFO_CLASS
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xC0000003L)
#endif

// the path tracker of ntdll.cpp: the path each handle was opened with
usvfs::UnicodeString lookupHandlePath(HANDLE handle);

namespace usvfs::dirlisting
{
namespace
{

// ---------------------------------------------------------------------------------
// record layouts

// Where the fields a listing touches lie in the records of one information class.
// Every directory record starts with NextEntryOffset and ends with the name.
struct Layout
{
  FILE_INFORMATION_CLASS informationClass;
  ULONG nameLengthOffset;
  ULONG nameOffset;
  // 0 for the classes without an 8.3 name
  ULONG shortNameLengthOffset;
  ULONG shortNameOffset;
};

template <class Record>
constexpr Layout layoutOf(FILE_INFORMATION_CLASS informationClass)
{
  Layout layout{informationClass, offsetof(Record, FileNameLength),
                offsetof(Record, FileName), 0, 0};
  if constexpr (requires(Record r) { r.ShortName; }) {
    layout.shortNameLengthOffset = offsetof(Record, ShortNameLength);
    layout.shortNameOffset       = offsetof(Record, ShortName);
  }
  return layout;
}

constexpr Layout LAYOUTS[] = {
    layoutOf<FILE_DIRECTORY_INFORMATION>(FileDirectoryInformation),
    layoutOf<FILE_FULL_DIR_INFORMATION>(FileFullDirectoryInformation),
    layoutOf<FILE_BOTH_DIR_INFORMATION>(FileBothDirectoryInformation),
    layoutOf<FILE_NAMES_INFORMATION>(FileNamesInformation),
    layoutOf<FILE_ID_BOTH_DIR_INFORMATION>(FileIdBothDirectoryInformation),
    layoutOf<FILE_ID_FULL_DIR_INFORMATION>(FileIdFullDirectoryInformation),
    layoutOf<FILE_ID_EXTD_DIR_INFORMATION>(FileIdExtdDirectoryInformation),
    layoutOf<FILE_ID_EXTD_BOTH_DIR_INFORMATION>(FileIdExtdBothDirectoryInformation),
    layoutOf<FILE_ID_64_EXTD_DIR_INFORMATION>(FileId64ExtdDirectoryInformation),
    layoutOf<FILE_ID_64_EXTD_BOTH_DIR_INFORMATION>(FileId64ExtdBothDirectoryInformation),
    layoutOf<FILE_ID_ALL_EXTD_DIR_INFORMATION>(FileIdAllExtdDirectoryInformation),
    layoutOf<FILE_ID_ALL_EXTD_BOTH_DIR_INFORMATION>(
        FileIdAllExtdBothDirectoryInformation),
};

const Layout* findLayout(FILE_INFORMATION_CLASS informationClass)
{
  for (const Layout& layout : LAYOUTS) {
    if (layout.informationClass == informationClass) {
      return &layout;
    }
  }
  return nullptr;
}

ULONG readUlong(const BYTE* p)
{
  ULONG v;
  std::memcpy(&v, p, sizeof(v));
  return v;
}

void writeUlong(BYTE* p, ULONG v)
{
  std::memcpy(p, &v, sizeof(v));
}

// A record as the system returned it, read without assuming its alignment.
struct RecordView
{
  const BYTE* data;
  ULONG size;  // fixed part plus name, as far as it lies in the buffer
  ULONG next;  // NextEntryOffset
  std::wstring_view name;
};

// Walks the records of one read; `length` is what the status block reported.
class RecordWalker
{
public:
  RecordWalker(const Layout& layout, const BYTE* data, ULONG length)
      : m_layout(layout), m_data(data), m_length(length)
  {}

  bool next(RecordView& out)
  {
    if (m_done || m_offset + m_layout.nameOffset > m_length) {
      return false;
    }
    const BYTE* p          = m_data + m_offset;
    const ULONG nameLength = readUlong(p + m_layout.nameLengthOffset);
    const ULONG available  = m_length - m_offset - m_layout.nameOffset;
    const ULONG nameBytes  = std::min(nameLength, available) & ~1UL;
    out.data               = p;
    out.size               = m_layout.nameOffset + nameBytes;
    out.next               = readUlong(p);
    out.name = {reinterpret_cast<const wchar_t*>(p + m_layout.nameOffset),
                nameBytes / sizeof(wchar_t)};
    if (out.next == 0) {
      m_done = true;
    } else {
      m_offset += out.next;
    }
    return true;
  }

private:
  const Layout& m_layout;
  const BYTE* m_data;
  ULONG m_length;
  ULONG m_offset = 0;
  bool m_done    = false;
};

// Fills the caller's buffer with records, each at an 8-byte boundary as the
// filesystems place them, linked through NextEntryOffset.
class Output
{
public:
  enum class Result
  {
    Written,
    // no room left for the record; nothing was written
    Full,
    // the record does not fit the empty buffer: its fixed part and as much of the name
    // as fits were written, as ntdll does, with STATUS_BUFFER_OVERFLOW
    Partial,
  };

  Output(const Layout& layout, BYTE* buffer, ULONG length, bool singleEntry)
      : m_layout(layout), m_buffer(buffer), m_length(length), m_single(singleEntry)
  {}

  bool empty() const { return m_last < 0; }
  bool done() const { return m_partial || (m_single && !empty()); }
  bool partial() const { return m_partial; }
  ULONG used() const { return m_used; }

  // Writes a record under `name`; `fixed` holds the fields before the name.
  // A renamed record loses its 8.3 name, which belongs to its real folder.
  Result put(const BYTE* fixed, std::wstring_view name, bool renamed)
  {
    if (done()) {
      return Result::Full;  // cov-exclude: only a second record of one disk read reaches a finished output, see fillRegular
    }
    const ULONG nameBytes = static_cast<ULONG>(name.size() * sizeof(wchar_t));
    const ULONG size      = m_layout.nameOffset + nameBytes;
    const ULONG offset    = empty() ? 0 : (m_used + 7) & ~7UL;
    if (offset + size > m_length) {
      if (!empty()) {
        return Result::Full;
      }
      // the caller's buffer holds at least the fixed part, or the query was forwarded
      write(0, fixed, name, renamed, m_length - m_layout.nameOffset);
      m_last    = 0;
      m_used    = m_length;
      m_partial = true;
      return Result::Partial;
    }
    write(offset, fixed, name, renamed, nameBytes);
    if (m_last >= 0) {
      writeUlong(m_buffer + m_last, offset - static_cast<ULONG>(m_last));
    }
    m_last = static_cast<LONG>(offset);
    m_used = offset + size;
    return Result::Written;
  }

private:
  void write(ULONG offset, const BYTE* fixed, std::wstring_view name, bool renamed,
             ULONG nameRoom)
  {
    BYTE* p = m_buffer + offset;
    std::memcpy(p, fixed, m_layout.nameOffset);
    writeUlong(p, 0);
    writeUlong(p + m_layout.nameLengthOffset,
               static_cast<ULONG>(name.size() * sizeof(wchar_t)));
    const size_t copied = std::min<size_t>(nameRoom, name.size() * sizeof(wchar_t));
    std::memcpy(p + m_layout.nameOffset, name.data(), copied);
    // zero the padding up to the next record boundary, which callers that read the
    // name as a C string rely on more often than they should
    const size_t end    = offset + m_layout.nameOffset + copied;
    const size_t padded = std::min<size_t>((end + 7) & ~size_t{7}, m_length);
    if (padded > end) {
      std::memset(m_buffer + end, 0, padded - end);
    }
    if (renamed && m_layout.shortNameLengthOffset != 0) {
      p[m_layout.shortNameLengthOffset] = 0;
      std::memset(p + m_layout.shortNameOffset, 0, 12 * sizeof(wchar_t));
    }
  }

  const Layout& m_layout;
  BYTE* m_buffer;
  ULONG m_length;
  bool m_single;
  LONG m_last    = -1;
  ULONG m_used   = 0;
  bool m_partial = false;
};

// ---------------------------------------------------------------------------------
// names

// Upper case form of a name, the key of every name comparison in a listing. ASCII is
// folded here; anything else as ush::to_upper folded it before, through LCMapStringW.
void foldName(std::wstring_view name, std::wstring& out)
{
  out.resize(name.size());
  bool ascii = true;
  for (size_t i = 0; i < name.size(); ++i) {
    const wchar_t c = name[i];
    if (c >= 0x80) {
      ascii = false;
      break;
    }
    out[i] = (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - (L'a' - L'A')) : c;
  }
  if (!ascii && !name.empty()) {
    ::LCMapStringW(LOCALE_INVARIANT, LCMAP_UPPERCASE, name.data(),
                   static_cast<int>(name.size()), out.data(),
                   static_cast<int>(out.size()));
  }
}

std::wstring folded(std::wstring_view name)
{
  std::wstring out;
  foldName(name, out);
  return out;
}

// Matches names against the pattern of a query as the filesystem does, DOS wildcards
// included. Without RtlIsNameInExpression (Wine), the tree's own matching is used.
class NameMatcher
{
public:
  explicit NameMatcher(const std::optional<std::wstring>& pattern)
  {
    if (!pattern || pattern->empty() || *pattern == L"*") {
      return;
    }
    m_upcased = folded(*pattern);
    m_hasPattern = true;
  }

  bool matches(std::wstring_view name) const
  {
    if (!m_hasPattern) {
      return true;
    }
    if (isNameInExpression() != nullptr) {
      UNICODE_STRING expression{
          static_cast<USHORT>(m_upcased.size() * sizeof(wchar_t)),
          static_cast<USHORT>(m_upcased.size() * sizeof(wchar_t)),
          const_cast<PWSTR>(m_upcased.data())};
      UNICODE_STRING candidate{static_cast<USHORT>(name.size() * sizeof(wchar_t)),
                               static_cast<USHORT>(name.size() * sizeof(wchar_t)),
                               const_cast<PWSTR>(name.data())};
      return isNameInExpression()(&expression, &candidate, TRUE, nullptr) != FALSE;
    }
    return matchesDosPattern(m_upcased.c_str(), folded(name).c_str());
  }

private:
  using IsNameInExpression = BOOLEAN(NTAPI*)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN,
                                             PWCH);

  static IsNameInExpression isNameInExpression()
  {
    static const IsNameInExpression fn = reinterpret_cast<IsNameInExpression>(
        ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "RtlIsNameInExpression"));
    return fn;
  }

  std::wstring m_upcased;
  bool m_hasPattern = false;
};

// ---------------------------------------------------------------------------------
// reading folders

// Opens a folder for listing, past the usvfs open hooks: these folders are real ones
// (the mod folders the tree points to) and need neither a reroute nor tracking. Falls
// back to a hooked open for a folder that only exists virtually, unless
// `hookedFallback` is false.
HANDLE openFolder(const std::wstring& path, bool hookedFallback = true)
{
  HANDLE handle = INVALID_HANDLE_VALUE;
  {
    UNICODE_STRING ntPath{};
    if (RtlDosPathNameToRelativeNtPathName_U_WithStatus(path.c_str(), &ntPath, nullptr,
                                                        nullptr) >= 0) {
      OBJECT_ATTRIBUTES attributes{};
      attributes.Length     = sizeof(attributes);
      attributes.ObjectName = &ntPath;
      attributes.Attributes = 0x40;  // OBJ_CASE_INSENSITIVE
      IO_STATUS_BLOCK status{};
      HANDLE opened = nullptr;
      NTSTATUS res;
      {
        FunctionGroupLock internal(MutExHookGroup::INTERNAL_IO);
        res = ::NtOpenFile(&opened, FILE_LIST_DIRECTORY | SYNCHRONIZE, &attributes,
                           &status, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                               FILE_OPEN_FOR_BACKUP_INTENT);
      }
      ::HeapFree(::GetProcessHeap(), 0, ntPath.Buffer);
      if (res >= 0) {
        handle = opened;
      }
    }
  }
  if (handle == INVALID_HANDLE_VALUE && hookedFallback) {
    handle = ::CreateFileW(path.c_str(), FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  }
  return handle;
}

// the size of the reads from mod folders: room for many records per system call
constexpr ULONG FOLDER_READ_SIZE = 64 * 1024;

// A real folder that mapped entries of the listing live in. Read on first need, once
// per information class, keeping the records of the files the entries want.
class SourceFolder
{
public:
  explicit SourceFolder(std::wstring path) : m_path(std::move(path)) {}

  // returns the slot of a file name in this folder
  size_t want(const std::wstring& fileName)
  {
    foldName(fileName, m_key);
    if (auto it = m_slots.find(m_key); it != m_slots.end()) {
      return it->second;
    }
    m_slots.emplace(m_key, m_wanted.size());
    m_wanted.push_back(fileName);
    return m_wanted.size() - 1;
  }

  // the record of a slot (fixed part, name as on disk), or null if missing
  const BYTE* record(size_t slot, const Layout& layout, std::vector<BYTE>& scratch)
  {
    if (m_readClass != layout.informationClass) {
      read(layout, scratch);
    }
    const Span& span = m_spans[slot];
    return span.size == 0 ? nullptr : m_records.data() + span.offset;
  }

  void release(size_t)
  {
    if (--m_pendingUses == 0) {
      m_records.clear();
      m_records.shrink_to_fit();
      m_spans.clear();
      m_spans.shrink_to_fit();
      m_readClass.reset();
    }
  }

  void addUse() { ++m_pendingUses; }

  // whether a query of this layout still has to read the folder
  bool needsRead(const Layout& layout) const
  {
    return m_pendingUses > 0 && m_readClass != layout.informationClass;
  }

  // reads the folder now, for a query of this layout (see prefetchFolders)
  void prepare(const Layout& layout, std::vector<BYTE>& scratch)
  {
    if (m_readClass != layout.informationClass) {
      read(layout, scratch);
    }
  }

private:
  void read(const Layout& layout, std::vector<BYTE>& scratch)
  {
    m_readClass = layout.informationClass;
    m_records.clear();
    m_spans.assign(m_wanted.size(), {});
    size_t missing = m_wanted.size();

    HANDLE folder = openFolder(m_path);
    if (folder == INVALID_HANDLE_VALUE) {
      spdlog::get("hooks")->warn("failed to open {} to list mapped files: {}",
                                 ush::string_cast<std::string>(m_path,
                                                               ush::CodePage::UTF8),
                                 ::GetLastError());
      return;
    }

    // one wanted file: ask for it by name rather than read a folder that may be large
    std::optional<UnicodeString> byName;
    if (m_wanted.size() == 1 && m_wanted[0] != L".") {
      byName.emplace(m_wanted[0].c_str(), m_wanted[0].size());
    }

    scratch.resize(FOLDER_READ_SIZE);
    std::wstring key;
    bool first = true;
    while (missing > 0) {
      IO_STATUS_BLOCK status{};
      const NTSTATUS res = ::NtQueryDirectoryFile(
          folder, nullptr, nullptr, nullptr, &status, scratch.data(), FOLDER_READ_SIZE,
          layout.informationClass, FALSE,
          byName && first ? static_cast<PUNICODE_STRING>(*byName) : nullptr, FALSE);
      first = false;
      if (res != STATUS_SUCCESS || status.Information == 0) {
        if (res != STATUS_SUCCESS && res != STATUS_NO_MORE_FILES &&
            res != STATUS_NO_SUCH_FILE) {
          spdlog::get("hooks")->warn(
              "failed to list {}: {:#x}",
              ush::string_cast<std::string>(m_path, ush::CodePage::UTF8),
              static_cast<uint32_t>(res));
        }
        break;
      }
      RecordWalker walker(layout, scratch.data(),
                          static_cast<ULONG>(status.Information));
      RecordView record;
      while (missing > 0 && walker.next(record)) {
        foldName(record.name, key);
        auto it = m_slots.find(key);
        if (it != m_slots.end() && m_spans[it->second].size == 0) {
          // the records of a folder share one block, each at an 8-byte offset as the
          // output wants them read
          const size_t offset = (m_records.size() + 7) & ~size_t{7};
          m_records.resize(offset + record.size);
          std::memcpy(m_records.data() + offset, record.data, record.size);
          m_spans[it->second] = {offset, record.size};
          --missing;
        }
      }
    }
    ::CloseHandle(folder);
  }

  struct Span
  {
    size_t offset = 0;
    size_t size   = 0;
  };

  std::wstring m_path;
  std::unordered_map<std::wstring, size_t> m_slots;
  std::vector<std::wstring> m_wanted;
  std::optional<FILE_INFORMATION_CLASS> m_readClass;
  // the records kept, one after the other, and where each slot's lies
  std::vector<BYTE> m_records;
  std::vector<Span> m_spans;
  size_t m_pendingUses = 0;
  std::wstring m_key;
};

// ---------------------------------------------------------------------------------
// reading many folders at once

// A listing whose mapped entries live in this many mod folders or more reads them on
// several threads: with a long mod list one game folder (meshes, textures, an
// animation folder) gathers files from hundreds of mods, and the time goes into
// opening, reading and closing each of their folders, system calls that run side by
// side on other cores. Fewer folders are read on the calling thread alone.
constexpr size_t PARALLEL_FOLDERS = 8;
// helper threads at most, besides the calling thread, which reads too
constexpr unsigned MAX_HELPERS = 3;

// The folders of one prefetch. Helpers and the calling thread take folders by index
// until none is left; the calling thread then waits for the helpers that are still
// reading. A helper counts itself as reading before it takes an index, so one that
// took a folder is always waited for; one that only starts after the last folder was
// taken finds nothing and never touches the folders, which the listing may have
// dropped by then.
struct PrefetchJob
{
  std::vector<SourceFolder*> folders;
  const Layout* layout = nullptr;
  std::atomic<size_t> next{0};
  std::mutex mutex;
  std::condition_variable done;
  size_t reading = 0;  // helpers between taking an index and being done with it

  // reads folders until none is left
  void work(bool helper)
  {
    std::vector<BYTE> scratch;
    // the reads of a folder pass straight to ntdll, as on the calling thread, which is
    // in the listing hook
    FunctionGroupLock findFiles(MutExHookGroup::FIND_FILES);
    for (;;) {
      if (helper) {
        std::lock_guard lock(mutex);
        ++reading;
      }
      const size_t i = next.fetch_add(1);
      if (i < folders.size()) {
        if (!helper) {
          folders[i]->prepare(*layout, scratch);
        } else {
          try {
            folders[i]->prepare(*layout, scratch);
          } catch (...) {  // cov-exclude: needs an allocation to fail on a helper
            // out of memory on a helper, where nothing may escape: the folder keeps
            // the records read so far
          }  // cov-exclude: as above
        }
      }
      if (helper) {
        std::lock_guard lock(mutex);
        if (--reading == 0) {
          done.notify_all();
        }
      }
      if (i >= folders.size()) {
        return;
      }
    }
  }
};

struct HelperStart
{
  std::shared_ptr<PrefetchJob> job;
  // a reference on the usvfs module, which stays loaded until the helper returns
  HMODULE module;
};

VOID CALLBACK prefetchHelper(PTP_CALLBACK_INSTANCE instance, PVOID context)
{
  std::unique_ptr<HelperStart> start(static_cast<HelperStart*>(context));
  ::FreeLibraryWhenCallbackReturns(instance, start->module);
  start->job->work(true);
}

unsigned helperCount(size_t folders)
{
  static const unsigned cores = [] {
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    return static_cast<unsigned>(info.dwNumberOfProcessors);
  }();
  if (folders < PARALLEL_FOLDERS || cores < 2) {
    return 0;
  }
  return static_cast<unsigned>(
      std::min<size_t>({MAX_HELPERS, cores - 1, folders / (PARALLEL_FOLDERS / 2)}));
}

// Reads the folders of a listing that a query of this layout needs, on helper threads
// of the process' thread pool as well as the calling thread, before the entries are
// given out. The records come out the same as when each folder is read on first need.
void prefetchFolders(std::vector<SourceFolder>& folders, const Layout& layout)
{
  auto job    = std::make_shared<PrefetchJob>();
  job->layout = &layout;
  for (SourceFolder& folder : folders) {
    if (folder.needsRead(layout)) {
      job->folders.push_back(&folder);
    }
  }
  const unsigned helpers = helperCount(job->folders.size());
  for (unsigned i = 0; i < helpers; ++i) {
    HMODULE module = nullptr;
    if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                              reinterpret_cast<LPCWSTR>(&prefetchHelper), &module)) {
      break;  // cov-exclude: the module of this code is always found
    }
    auto* start = new HelperStart{job, module};
    if (!::TrySubmitThreadpoolCallback(prefetchHelper, start, nullptr)) {
      // cov-exclude-begin: the process' thread pool refuses work only when out of memory
      delete start;
      ::FreeLibrary(module);
      break;
      // cov-exclude-end
    }
  }
  job->work(false);
  std::unique_lock lock(job->mutex);
  job->done.wait(lock, [&] {
    return job->reading == 0;
  });
}

// ---------------------------------------------------------------------------------
// listings

struct MappedEntry
{
  size_t folder;
  size_t slot;
  // the name the entry is listed under
  std::wstring name;
  // whether that differs from the name of the real file
  bool renamed;
};

class Listing
{
public:
  NTSTATUS answer(const Query& query, const Layout& layout);

  // set up before the listing is shared
  std::optional<std::wstring> pattern;
  // the pattern again, as the disk reads pass it
  std::optional<UnicodeString> nativePattern;
  HANDLE regularHandle  = INVALID_HANDLE_VALUE;  // own handle for the disk entries
  bool restartRegular   = false;
  std::unordered_set<std::wstring> shadowed;     // folded names of mapped entries
  std::vector<SourceFolder> folders;
  std::vector<MappedEntry> entries;

  ~Listing() { closeRegular(); }

private:
  // the disk entries are done with: their handle is not kept open until the caller's
  // handle closes, which would keep the folder from being renamed or deleted
  void closeRegular()
  {
    if (regularHandle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(regularHandle);
      regularHandle = INVALID_HANDLE_VALUE;
    }
  }

  NTSTATUS fillRegular(const Query& query, const Layout& layout, Output& out);
  void fillMapped(const Layout& layout, Output& out);

  std::mutex m_mutex;
  bool m_firstAnswer   = true;
  bool m_regularDone   = false;
  size_t m_nextEntry   = 0;
  std::vector<BYTE> m_staging;  // a read of disk entries
  std::vector<BYTE> m_pending;  // disk records read but not given out yet
  ULONG m_pendingLength = 0;
  // the class m_pending was read with: a query of another class cannot use them
  FILE_INFORMATION_CLASS m_pendingClass{};
  // disk records given out or hidden since the scan began
  size_t m_regularConsumed = 0;
  // disk records a scan begun again passes over, given out before it began again
  size_t m_regularSkip = 0;
  std::vector<BYTE> m_scratch;
  std::wstring m_key;
  // the class the folders were last read ahead for
  std::optional<FILE_INFORMATION_CLASS> m_prefetchedClass;
};

// Gives out the disk records of a read that no mapped entry shadows; keeps what does
// not fit for the next query.
NTSTATUS Listing::fillRegular(const Query& query, const Layout& layout, Output& out)
{
  auto drain = [&](const BYTE* data, ULONG length) -> bool {
    RecordWalker walker(layout, data, length);
    RecordView record;
    ULONG offset = 0;
    while (walker.next(record)) {
      if (m_regularSkip > 0) {
        // cov-exclude-begin: records are passed over only after kept ones were dropped, see below
        --m_regularSkip;
        offset += record.next;
        continue;
        // cov-exclude-end
      }
      foldName(record.name, m_key);
      const bool hidden = record.name != L"." && record.name != L".." &&
                          shadowed.contains(m_key);
      if (!hidden) {
        const Output::Result res = out.put(record.data, record.name, false);
        if (res != Output::Result::Written) {
          // keep this record, whole even if part of it went out, and the ones after it
          // cov-exclude-begin: disk records are kept only when one does not fit the buffer it was read for, which NTFS never returns: it places records at the same 8-byte boundaries as this output
          m_pending.assign(data + offset, data + length);
          m_pendingLength = length - offset;
          m_pendingClass  = layout.informationClass;
          return false;
          // cov-exclude-end
        }
      }
      ++m_regularConsumed;
      offset += record.next;
    }
    return true;
  };

  if (!m_pending.empty() && m_pendingClass != layout.informationClass) {
    // kept from a query of another class, in a layout this one cannot read: drop them
    // and read the disk entries again from the first one not given out
    // cov-exclude-begin: disk records are kept only when one does not fit the buffer it was read for, which NTFS never returns: it places records at the same 8-byte boundaries as this output
    m_pending.clear();
    m_pendingLength = 0;
    restartRegular  = true;
    m_regularSkip   = m_regularConsumed;
    // cov-exclude-end
  }

  if (!m_pending.empty()) {
    // cov-exclude-begin: disk records are kept only when one does not fit the buffer it was read for, which NTFS never returns: it places records at the same 8-byte boundaries as this output
    std::vector<BYTE> pending;
    pending.swap(m_pending);
    const ULONG length = m_pendingLength;
    m_pendingLength    = 0;
    if (!drain(pending.data(), length)) {
      return STATUS_SUCCESS;
    }
  }
    // cov-exclude-end

  const HANDLE source =
      regularHandle != INVALID_HANDLE_VALUE ? regularHandle : query.handle;
  while (out.empty()) {
    IO_STATUS_BLOCK status{};
    const BOOLEAN restart = restartRegular ? TRUE : FALSE;
    restartRegular        = false;
    // while passing over records given out before, read many at a time; what does not
    // fit the caller's buffer once they are passed is kept as usual
    const bool skipping = m_regularSkip > 0;
    const ULONG readSize =
        skipping ? std::max(query.length, FOLDER_READ_SIZE) : query.length;
    const ULONG single = skipping ? 0 : (query.flags & SL_RETURN_SINGLE_ENTRY);
    m_staging.resize(readSize);
    NTSTATUS res;
    if (query.ex) {
      res = ::NtQueryDirectoryFileEx(
          source, nullptr, nullptr, nullptr, &status, m_staging.data(), readSize,
          query.informationClass, single | (restart ? SL_RESTART_SCAN : 0),
          nativePattern ? static_cast<PUNICODE_STRING>(*nativePattern) : nullptr);
    } else {
      res = ::NtQueryDirectoryFile(source, nullptr, nullptr, nullptr, &status,
                                   m_staging.data(), readSize, query.informationClass,
                                   single != 0,
                                   nativePattern
                                       ? static_cast<PUNICODE_STRING>(*nativePattern)
                                       : nullptr,
                                   restart);
    }
    if (res == STATUS_BUFFER_OVERFLOW) {
      // the first record does not fit the caller's buffer: give its start, as ntdll
      // does, and the filesystem gives it again on the next query
      const ULONG given =
          static_cast<ULONG>(std::min<ULONG_PTR>(status.Information, query.length));
      std::memcpy(query.buffer, m_staging.data(), given);
      query.statusBlock->Status      = res;
      query.statusBlock->Information = given;
      return STATUS_BUFFER_OVERFLOW;
    }
    if (res == STATUS_INVALID_INFO_CLASS) {
      // a class the filesystem does not give (Wine 10: the extended id ones): the
      // caller is told, as ntdll tells it, and asks again with another class
      // cov-exclude-begin: every class a listing lays out is given by Windows' filesystems; Wine 10 refuses 60 and 63 (run under Wine)
      restartRegular = restart != FALSE;
      return res;
      // cov-exclude-end
    }
    if (res != STATUS_SUCCESS || status.Information == 0) {
      // the end of the disk entries, or an error that ends them as it did before
      m_regularDone = true;
      closeRegular();
      return STATUS_NO_MORE_FILES;
    }
    if (!drain(m_staging.data(), static_cast<ULONG>(status.Information))) {
      break;  // cov-exclude: disk records are kept only when one does not fit the buffer it was read for, which NTFS never returns: it places records at the same 8-byte boundaries as this output
    }
  }
  return STATUS_SUCCESS;
}

void Listing::fillMapped(const Layout& layout, Output& out)
{
  if (m_prefetchedClass != layout.informationClass && m_nextEntry < entries.size()) {
    m_prefetchedClass = layout.informationClass;
    if (folders.size() >= PARALLEL_FOLDERS) {
      prefetchFolders(folders, layout);
    }
  }
  while (m_nextEntry < entries.size() && !out.done()) {
    const MappedEntry& entry = entries[m_nextEntry];
    SourceFolder& folder     = folders[entry.folder];
    const BYTE* record = folder.record(entry.slot, layout, m_scratch);
    if (record != nullptr) {
      const Output::Result res = out.put(record, entry.name, entry.renamed);
      if (res == Output::Result::Full || res == Output::Result::Partial) {
        // listed again by the next query
        return;
      }
    }
    folder.release(entry.slot);
    ++m_nextEntry;
  }
}

NTSTATUS Listing::answer(const Query& query, const Layout& layout)
{
  std::lock_guard lock(m_mutex);
  Output out(layout, static_cast<BYTE*>(query.buffer), query.length,
             (query.flags & SL_RETURN_SINGLE_ENTRY) != 0);
  const bool firstAnswer = std::exchange(m_firstAnswer, false);

  if (!m_regularDone) {
    const NTSTATUS res = fillRegular(query, layout, out);
    if (res == STATUS_BUFFER_OVERFLOW) {
      return res;
    }
    if (res == STATUS_INVALID_INFO_CLASS) {
      // cov-exclude-begin: every class a listing lays out is given by Windows' filesystems; Wine 10 refuses 60 and 63 (run under Wine)
      m_firstAnswer                  = firstAnswer;
      query.statusBlock->Status      = res;
      query.statusBlock->Information = 0;
      return res;
      // cov-exclude-end
    }
  }
  if (m_regularDone && out.empty()) {
    fillMapped(layout, out);
  }

  NTSTATUS res;
  if (out.partial()) {
    res = STATUS_BUFFER_OVERFLOW;
  } else if (!out.empty()) {
    res = STATUS_SUCCESS;
  } else {
    res = firstAnswer ? STATUS_NO_SUCH_FILE : STATUS_NO_MORE_FILES;
  }
  query.statusBlock->Status      = res;
  query.statusBlock->Information = out.used();
  return res;
}

// the folder a mapped entry's real file lives in, and its name there
std::pair<std::wstring, std::wstring> splitRealPath(std::wstring realPath)
{
  // a folder mapped with all it holds ends with a separator
  while (realPath.size() > 1 &&
         (realPath.back() == L'\\' || realPath.back() == L'/')) {
    realPath.pop_back();
  }
  const size_t sep = realPath.find_last_of(L"\\/");
  if (sep == std::wstring::npos) {
    return {std::wstring(), realPath};
  }
  std::wstring folder = realPath.substr(0, sep);
  if (folder.size() == 2 && folder[1] == L':') {
    folder += L'\\';
  }
  if (folder.length() >= MAX_PATH && !ush::startswith(folder.c_str(), LR"(\\?\)")) {
    folder = LR"(\\?\)" + folder;
  }
  return {std::move(folder), realPath.substr(sep + 1)};
}

struct TreeChild
{
  std::string name;
  std::string target;  // the real path, UTF-8
  // the virtual path, for a folder the tree has no target for
  std::wstring folderPath;
};

// Copies the mapped children of a folder out of the tree, under the context lock only
// for the copy. Returns false if the tree does not hold the folder.
bool readTreeFolder(const UnicodeString& virtualPath, std::vector<TreeChild>& children)
{
  LPCWSTR path = static_cast<LPCWSTR>(virtualPath);
  if (wcsncmp(path, LR"(\\?\)", 4) == 0 || wcsncmp(path, LR"(\??\)", 4) == 0) {
    path += 4;
  }
  const HookContext::ConstPtr context = READ_CONTEXT();
  const auto node = context->redirectionTable()->findNode(boost::filesystem::path(path));
  if (node.get() == nullptr) {
    return false;
  }
  children.reserve(node->numNodes());
  for (auto it = node->filesBegin(); it != node->filesEnd(); ++it) {
    const auto& child = it->second;
    if (child->hasFlag(usvfs::shared::FLAG_DUMMY)) {
      continue;
    }
    const auto& target = child->data().linkTarget;
    if (target.length() > 0) {
      children.push_back(
          {child->name(), std::string(target.c_str(), target.length()), {}});
    } else if (child->isDirectory()) {
      children.push_back({child->name(), {}, child->path().wstring()});
    }
  }
  return true;
}

std::shared_ptr<Listing> makeListing(const Query& query, const std::wstring* searchPath,
                                     std::optional<std::wstring> pattern)
{
  auto listing     = std::make_shared<Listing>();
  listing->pattern = std::move(pattern);
  if (listing->pattern) {
    listing->nativePattern.emplace(listing->pattern->c_str(), listing->pattern->size());
  }

  const UnicodeString virtualPath =
      searchPath ? UnicodeString(searchPath->c_str()) : lookupHandlePath(query.handle);
  std::vector<TreeChild> children;
  bool inTree = false;
  if (virtualPath.size() > 0) {
    inTree = readTreeFolder(virtualPath, children);
    if (!inTree) {
      // a path with the 8.3 short name of a folder (C:\PROGRA~2\...) misses the
      // tree, which has the long names; the open hooks look it up the same way
      LPCWSTR path = static_cast<LPCWSTR>(virtualPath);
      if (wcsncmp(path, LR"(\\?\)", 4) == 0 || wcsncmp(path, LR"(\??\)", 4) == 0) {
        path += 4;
      }
      const std::wstring longPath = withLongNames(path);
      if (!longPath.empty()) {
        inTree = readTreeFolder(UnicodeString(longPath.c_str()), children);
      }
    }
  }
  if (!inTree) {
    // nothing of the mods is in this folder, and its open was not rerouted: the
    // system lists it (folders outside the game's, the game's own folders above Data)
    return nullptr;
  }

  // the disk entries are read through the handle the caller asked for, or, for a
  // handle opened for a search, through the folder on disk at the caller's path if
  // there is one: the open hooks rerouted the caller's handle to the folder of a mod,
  // where a create (CreateFileW) of the same path stays on disk. MO2 Revamped: that
  // folder is opened here past the hooks; a hooked CreateFileW of a folder asked for
  // its attributes twice and looked it up in the tree twice, on every listing. Without
  // a folder on disk the create was rerouted where the caller's handle points, the same
  // tree target, so the caller's handle is read as before.
  if (searchPath) {
    listing->regularHandle = openFolder(*searchPath, false);
  }

  if (children.empty()) {
    return listing;
  }

  const NameMatcher matcher(listing->pattern);
  std::unordered_map<std::wstring, size_t> folderIndex;
  std::wstring wideName;
  std::wstring folderKey;
  listing->entries.reserve(children.size());
  for (const TreeChild& child : children) {
    wideName = ush::string_cast<std::wstring>(child.name, ush::CodePage::UTF8);
    if (!matcher.matches(wideName)) {
      continue;
    }
    auto [folderPath, fileName] = splitRealPath(
        child.target.empty()
            ? child.folderPath
            : ush::string_cast<std::wstring>(child.target, ush::CodePage::UTF8));
    if (folderPath.empty() || fileName.empty()) {
      continue;
    }
    foldName(folderPath, folderKey);
    auto it = folderIndex.find(folderKey);
    if (it == folderIndex.end()) {
      it = folderIndex.emplace(folderKey, listing->folders.size()).first;
      listing->folders.emplace_back(folderPath);
    }
    SourceFolder& folder = listing->folders[it->second];
    const size_t slot    = folder.want(fileName);
    folder.addUse();
    std::wstring key = folded(wideName);
    if (!listing->shadowed.insert(key).second) {
      // two tree names that fold alike: list the first
      folder.release(slot);
      continue;
    }
    // listed under another name than the real file's, if only in case
    const bool renamed = fileName != wideName;
    listing->entries.push_back({it->second, slot, wideName, renamed});
  }
  return listing;
}

// ---------------------------------------------------------------------------------
// handle registries, outside the hook context

template <class Value>
class HandleMap
{
public:
  std::shared_ptr<Value> find(HANDLE handle)
  {
    if (m_count.load(std::memory_order_acquire) == 0 || m_closed.contains(handle)) {
      return nullptr;
    }
    std::shared_lock lock(m_mutex);
    auto it = m_map.find(handle);
    return it == m_map.end() ? nullptr : it->second;
  }

  // inserts unless the handle has a value already; returns the value it has then
  std::shared_ptr<Value> insert(HANDLE handle, std::shared_ptr<Value> value,
                                bool replace)
  {
    std::shared_ptr<Value> old;
    std::shared_ptr<Value> result;
    std::vector<std::shared_ptr<Value>> closed;
    {
      std::unique_lock lock(m_mutex);
      takeClosed(closed);
      auto [it, inserted] = m_map.try_emplace(handle, value);
      if (inserted) {
        m_present.add(handle);
      }
      if (!inserted && replace) {
        old        = std::move(it->second);
        it->second = value;
      }
      result = it->second;
      m_count.store(m_map.size(), std::memory_order_release);
    }
    // `old` and the values of closed handles are destroyed here, outside the lock
    return result;
  }

  // the value is destroyed by the caller, outside the lock
  std::shared_ptr<Value> take(HANDLE handle)
  {
    if (m_count.load(std::memory_order_acquire) == 0) {
      return nullptr;
    }
    std::vector<std::shared_ptr<Value>> closed;
    std::unique_lock lock(m_mutex);
    // a reopened value stops counting as closed
    takeClosed(closed);
    return takeLocked(handle);
  }

  // for a handle being closed: neither waits for the lock nor frees memory (see
  // ClosedHandles); the entry goes at the next insert or take()
  void forgetOnClose(HANDLE handle)
  {
    if (m_count.load(std::memory_order_acquire) == 0 || !m_present.mayHold(handle) ||
        m_closed.contains(handle)) {
      return;
    }
    if (m_closed.note(handle) && !m_closed.nearlyFull()) {
      return;
    }
    // a thousand closes and no listing since: see HandleTracker::erase in ntdll.cpp
    std::vector<std::shared_ptr<Value>> closed;  // cov-exclude: needs a thousand closes
    std::unique_lock lock(m_mutex, std::try_to_lock);  // cov-exclude: as above
    if (lock.owns_lock()) {                        // cov-exclude: as above
      takeClosed(closed);                          // cov-exclude: as above
      closed.push_back(takeLocked(handle));        // cov-exclude: as above
    }
  }

private:

  std::shared_ptr<Value> takeLocked(HANDLE handle)
  {
    auto it = m_map.find(handle);
    if (it == m_map.end()) {
      return nullptr;
    }
    std::shared_ptr<Value> value = std::move(it->second);
    m_map.erase(it);
    m_present.remove(handle);
    m_count.store(m_map.size(), std::memory_order_release);
    return value;
  }

  // the values go to `out`, to be destroyed after the lock is released
  void takeClosed(std::vector<std::shared_ptr<Value>>& out)
  {
    m_closed.drain([&](HANDLE handle) {
      if (std::shared_ptr<Value> value = takeLocked(handle)) {
        out.push_back(std::move(value));
      }
    });
  }

  HandleCounters m_present;
  ClosedHandles<1024> m_closed;
  std::shared_mutex m_mutex;
  std::unordered_map<HANDLE, std::shared_ptr<Value>> m_map;
  std::atomic<size_t> m_count{0};
};

// never destroyed: hooks may still run on other threads while the DLL unloads
HandleMap<Listing>& listings     = *new HandleMap<Listing>;
HandleMap<std::wstring>& searchPaths = *new HandleMap<std::wstring>;
// kept for a handle whose queries all go to ntdll, so that is decided once
const std::shared_ptr<Listing>& passThrough =
    *new std::shared_ptr<Listing>(std::make_shared<Listing>());

std::optional<std::wstring> patternOf(const Query& query)
{
  if (query.fileName == nullptr || query.fileName->Length == 0 ||
      query.fileName->Buffer == nullptr) {
    return std::nullopt;
  }
  return std::wstring(query.fileName->Buffer, query.fileName->Length / sizeof(wchar_t));
}

// ---------------------------------------------------------------------------------
// completion

constexpr FILE_INFORMATION_CLASS FILE_MODE_INFORMATION_CLASS =
    static_cast<FILE_INFORMATION_CLASS>(16);  // FileModeInformation
constexpr ULONG SYNCHRONOUS_MODES = 0x10 | 0x20;  // FILE_SYNCHRONOUS_IO_(NON)ALERT

// Whether the system completes the I/O of a handle before its calls return.
bool isSynchronous(HANDLE handle)
{
  FILE_MODE_INFORMATION mode{};
  IO_STATUS_BLOCK status{};
  const NTSTATUS res = ::NtQueryInformationFile(handle, &status, &mode, sizeof(mode),
                                                FILE_MODE_INFORMATION_CLASS);
  return res >= 0 && (mode.Mode & SYNCHRONOUS_MODES) != 0;
}

// Whether a query that asks to be told of its end can be answered from the listing:
// only on a synchronous handle, where the end comes before the call returns, and not
// with an APC context but no APC routine, which on a handle tied to a completion port
// posts a packet there. The port cannot be read back (FileCompletionInformation can
// only be set), so those queries are left to ntdll.
bool canComplete(const Query& query)
{
  if (query.apcRoutine == nullptr && query.apcContext != nullptr) {
    return false;
  }
  return isSynchronous(query.handle);
}

using PS_APC_ROUTINE   = VOID(NTAPI*)(PVOID, PVOID, PVOID);
using NtQueueApcThread_type = NTSTATUS(NTAPI*)(HANDLE, PS_APC_ROUTINE, PVOID, PVOID,
                                               PVOID);

// Does what the system does when a query that it answered at once completes: signals
// the event and queues the APC, which the caller runs on its next alertable wait.
void complete(const Query& query, NTSTATUS res)
{
  if (query.event != nullptr) {
    ::SetEvent(query.event);
  }
  // a query that failed outright queues no APC
  const bool failed = static_cast<ULONG>(res) >= 0xC0000000UL;
  if (query.apcRoutine != nullptr && !failed) {
    static const NtQueueApcThread_type queueApc = reinterpret_cast<NtQueueApcThread_type>(
        ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueueApcThread"));
    if (queueApc != nullptr) {
      // called as PIO_APC_ROUTINE(ApcContext, IoStatusBlock, 0)
      queueApc(::GetCurrentThread(), reinterpret_cast<PS_APC_ROUTINE>(query.apcRoutine),
               query.apcContext, query.statusBlock, nullptr);
    }
  }
}

}  // namespace

bool matchesDosPattern(const wchar_t* p, const wchar_t* n)
{
  switch (*p) {
  case L'\0':
    return *n == L'\0';
  case L'*':
    for (;; ++n) {
      if (matchesDosPattern(p + 1, n)) {
        return true;
      }
      if (*n == L'\0') {
        return false;
      }
    }
  case L'<': {
    // any characters up to the last dot of the name, that dot included
    const wchar_t* lastDot = wcsrchr(n, L'.');
    const wchar_t* end     = lastDot != nullptr ? lastDot + 1 : n + wcslen(n);
    for (;; ++n) {
      if (matchesDosPattern(p + 1, n)) {
        return true;
      }
      if (n == end) {
        return false;
      }
    }
  }
  case L'>':
    // one character; none at a dot or at the end of the name, though a dot that
    // ends the name may be taken
    if (*n == L'\0') {
      return matchesDosPattern(p + 1, n);
    }
    if (*n == L'.') {
      return matchesDosPattern(p + 1, n) ||
             (n[1] == L'\0' && matchesDosPattern(p + 1, n + 1));
    }
    return matchesDosPattern(p + 1, n + 1);
  case L'"':
    // a dot, or nothing at the end of the name
    if (*n == L'.') {
      return matchesDosPattern(p + 1, n + 1);
    }
    return *n == L'\0' && matchesDosPattern(p + 1, n);
  default:
    if (*n == L'\0') {
      return false;
    }
    return (*p == L'?' || *p == *n) && matchesDosPattern(p + 1, n + 1);
  }
}

NTSTATUS queryNative(const Query& query)
{
  if (query.ex) {
    return ::NtQueryDirectoryFileEx(query.handle, query.event, query.apcRoutine,
                                    query.apcContext, query.statusBlock, query.buffer,
                                    query.length, query.informationClass, query.flags,
                                    query.fileName);
  }
  return ::NtQueryDirectoryFile(
      query.handle, query.event, query.apcRoutine, query.apcContext, query.statusBlock,
      query.buffer, query.length, query.informationClass,
      (query.flags & SL_RETURN_SINGLE_ENTRY) != 0, query.fileName,
      (query.flags & SL_RESTART_SCAN) != 0);
}

NTSTATUS query(const Query& query)
{
  const Layout* layout = findLayout(query.informationClass);
  // left to ntdll: classes without names, flags a listing does not serve, and what
  // ntdll rejects anyway
  if (layout == nullptr || query.statusBlock == nullptr || query.buffer == nullptr ||
      query.length < layout->nameOffset ||
      (query.flags & (SL_RETURN_ON_DISK_ENTRIES_ONLY | SL_INDEX_SPECIFIED | 0x10)) != 0) {
    return queryNative(query);
  }
  // a query that asks to be told of its end through an event or an APC is answered
  // here, and told so, when its handle is synchronous; asynchronous ones go to ntdll
  const bool notify = query.event != nullptr || query.apcRoutine != nullptr ||
                      query.apcContext != nullptr;
  if (notify && !canComplete(query)) {
    return queryNative(query);
  }

  const bool restart = (query.flags & SL_RESTART_SCAN) != 0;
  std::shared_ptr<Listing> listing = listings.find(query.handle);
  if (listing == passThrough) {
    return queryNative(query);
  }
  if (listing == nullptr || restart) {
    std::optional<std::wstring> pattern = patternOf(query);
    if (!pattern && listing != nullptr) {
      // a restart without a name keeps the pattern of the scan
      pattern = listing->pattern;
    }
    const std::shared_ptr<std::wstring> searchPath = searchPaths.find(query.handle);
    // the disk entries are read through the caller's handle unless a handle of the
    // listing's own reads them. On an asynchronous handle that read may pend, and the
    // system would then write into memory the listing has let go of: such a handle's
    // queries all go to ntdll, decided here once for the handle
    if (searchPath == nullptr && !isSynchronous(query.handle)) {
      listings.insert(query.handle, passThrough, true);
      return queryNative(query);
    }
    auto created = makeListing(query, searchPath.get(), std::move(pattern));
    if (created == nullptr) {
      listings.insert(query.handle, passThrough, true);
      return queryNative(query);
    }
    if (created->regularHandle == INVALID_HANDLE_VALUE && searchPath != nullptr &&
        !isSynchronous(query.handle)) {
      // cov-exclude-begin: the listing's own handle fails to open only when the folder went away, and handles opened for a search are synchronous
      listings.insert(query.handle, passThrough, true);
      return queryNative(query);
      // cov-exclude-end
    }
    created->restartRegular = restart;
    if (spdlog::get("hooks")->should_log(spdlog::level::debug)) {
      spdlog::get("hooks")->debug(
          "listing {} ({}): {} mapped entries from {} folders",
          ush::string_cast<std::string>(
              searchPath ? *searchPath
                         : std::wstring(static_cast<LPCWSTR>(
                               lookupHandlePath(query.handle))),
              ush::CodePage::UTF8),
          static_cast<int>(query.informationClass), created->entries.size(),
          created->folders.size());
    }
    listing = listings.insert(query.handle, std::move(created), restart);
  }
  const NTSTATUS res = listing->answer(query, *layout);
  if (notify) {
    complete(query, res);
  }
  return res;
}

void rememberSearchPath(HANDLE handle, const std::wstring& path)
{
  searchPaths.insert(handle, std::make_shared<std::wstring>(path), true);
}

void forgetHandle(HANDLE handle) noexcept
{
  try {
    listings.forgetOnClose(handle);
    searchPaths.forgetOnClose(handle);
  } catch (...) {  // cov-exclude: the destructors of the registries do not throw
  }  // cov-exclude: as above
}

void forgetListing(HANDLE handle) noexcept
{
  try {
    std::shared_ptr<Listing> listing = listings.take(handle);
  } catch (...) {
  }  // cov-exclude: the destructors of the registries do not throw
}

bool isInternalOpen()
{
  return HookCallContext::isGroupActive(MutExHookGroup::INTERNAL_IO);
}

}  // namespace usvfs::dirlisting
